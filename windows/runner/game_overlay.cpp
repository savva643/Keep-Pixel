#include "game_overlay.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

#include "overlay/overlay_shared.h"

namespace kpo = keep_pixel_overlay;

GameOverlay::GameOverlay(HWND host, std::function<void(bool, int64_t)> changed,
                         std::function<void()> hotkey_error,
                         std::function<void(int64_t, const char*)> native)
    : host_(host), changed_(std::move(changed)), hotkey_error_(std::move(hotkey_error)),
      native_(std::move(native)) { saved_.length = sizeof(WINDOWPLACEMENT); }
GameOverlay::~GameOverlay() {
  Hide(false);
  KillTimer(host_, kTimer);
  if (hotkey_) UnregisterHotKey(host_, kHotkey);
  for (auto& entry : games_) Forget(entry.second);
}
void GameOverlay::Register(int64_t game, DWORD pid, bool inject) {
  auto& g = games_[game];
  g.pid = pid;
  g.inject = inject;
  SetTimer(host_, kTimer, 100, nullptr);
  Tick();
}
void GameOverlay::Unregister(int64_t game) {
  if (visible_ && game_ == game) Hide(false);
  const auto it = games_.find(game);
  if (it != games_.end()) {
    Forget(it->second);
    games_.erase(it);
  }
  if (games_.empty()) KillTimer(host_, kTimer);
  Tick();
}
void GameOverlay::Forget(Game& g) {
  for (auto& m : g.mappings) {
    if (m.second.second) UnmapViewOfFile(m.second.second);
    if (m.second.first) CloseHandle(m.second.first);
  }
  g.mappings.clear();
}
bool GameOverlay::OwnsForeground() const {
  return GetAncestor(GetForegroundWindow(), GA_ROOT) == host_;
}

// The game a process belongs to: the started process itself or anything it
// started (engines often run the real game as a child of a small exe).
int64_t GameOverlay::GameOfProcess(DWORD pid) const {
  if (!pid || games_.empty()) return 0;
  for (const auto& entry : games_) {
    if (entry.second.pid == pid || entry.second.injected.count(pid)) return entry.first;
  }
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return 0;
  std::map<DWORD, DWORD> parents;
  PROCESSENTRY32W e{sizeof(e)};
  for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
    parents[e.th32ProcessID] = e.th32ParentProcessID;
  }
  CloseHandle(snap);
  DWORD current = pid;
  for (int depth = 0; depth < 8; ++depth) {
    const auto it = parents.find(current);
    if (it == parents.end() || it->second == 0 || it->second == current) break;
    current = it->second;
    for (const auto& entry : games_) if (entry.second.pid == current) return entry.first;
  }
  return 0;
}

int64_t GameOverlay::ForegroundGame(DWORD* process) const {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  if (process) *process = pid;
  // Cheap path first: most ticks see the same window.
  static DWORD last_pid = 0;
  static int64_t last_game = 0;
  static size_t last_count = 0;
  if (pid == last_pid && games_.size() == last_count &&
      (last_game == 0 || games_.count(last_game))) return last_game;
  last_pid = pid;
  last_count = games_.size();
  last_game = GameOfProcess(pid);
  return last_game;
}

void GameOverlay::Write(Game& g) {
  for (auto& m : g.mappings) {
    auto* shared = static_cast<kpo::Shared*>(m.second.second);
    if (!shared) continue;
    const auto length = static_cast<uint32_t>(std::min<size_t>(g.state.size(), kpo::kTextSize));
    InterlockedIncrement(&shared->sequence);  // Odd: writing.
    memcpy(shared->text, g.state.data(), length);
    shared->length = length;
    InterlockedIncrement(&shared->sequence);  // Even: done.
  }
}

void GameOverlay::SetState(int64_t game, const std::string& text) {
  const auto it = games_.find(game);
  if (it == games_.end()) return;
  it->second.state = text;
  Write(it->second);
}

// Loads the overlay DLL into a 64-bit game process, once.
void GameOverlay::Inject(int64_t game, Game& g, DWORD pid) {
  if (!g.injected.insert(pid).second) return;  // Tried already, good or bad.
  wchar_t exe[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (!n || n >= MAX_PATH) return;
  std::wstring dll(exe);
  dll = dll.substr(0, dll.find_last_of(L"\\/") + 1) + L"keep_pixel_overlay.dll";
  if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) return;

  HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                   PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                               FALSE, pid);
  if (!process) return;
  BOOL wow64 = FALSE;
  if (!IsWow64Process(process, &wow64) || wow64) {  // 32-bit games: no overlay.
    CloseHandle(process);
    return;
  }
  // The data the overlay reads, before it starts.
  wchar_t name[64];
  kpo::MappingName(pid, name, 64);
  HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                      sizeof(kpo::Shared), name);
  void* view = mapping ? MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(kpo::Shared)) : nullptr;
  if (!view) {
    if (mapping) CloseHandle(mapping);
    CloseHandle(process);
    return;
  }
  auto* shared = static_cast<kpo::Shared*>(view);
  memset(shared, 0, offsetof(kpo::Shared, text));
  shared->magic = kpo::kMagic;
  shared->version = kpo::kVersion;
  shared->launcher = reinterpret_cast<uint64_t>(host_);
  g.mappings[pid] = {mapping, view};
  Write(g);

  const size_t bytes = (dll.size() + 1) * sizeof(wchar_t);
  void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  bool loaded = false;
  if (remote && WriteProcessMemory(process, remote, dll.c_str(), bytes, nullptr)) {
    auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    if (HANDLE thread = CreateRemoteThread(process, nullptr, 0, load, remote, 0, nullptr)) {
      if (WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0) {
        DWORD code = 0;
        loaded = GetExitCodeThread(thread, &code) && code != 0;
      }
      CloseHandle(thread);
    }
  }
  if (remote) VirtualFreeEx(process, remote, 0, MEM_RELEASE);
  CloseHandle(process);
  if (!loaded) {
    UnmapViewOfFile(view);
    CloseHandle(mapping);
    g.mappings.erase(pid);
  }
  (void)game;
}

void GameOverlay::OnOverlayMessage(WPARAM wparam, LPARAM event) {
  const DWORD pid = static_cast<DWORD>(wparam);
  const int64_t game = GameOfProcess(pid);
  const auto it = games_.find(game);
  if (it == games_.end()) return;
  switch (event) {
    case kpo::kAttached:
      it->second.native = true;
      native_(game, "attached");
      Tick();  // Shift+Tab now belongs to the in-game overlay.
      break;
    case kpo::kOpened:
      native_(game, "opened");
      break;
    case kpo::kClosed:
      native_(game, "closed");
      break;
    case kpo::kOpenLauncher:
      SetVisible(game, true);
      break;
    default:
      break;
  }
}

void GameOverlay::Tick() {
  if (visible_ && !OwnsForeground()) Hide(false);
  DWORD process = 0;
  const int64_t game = ForegroundGame(&process);
  bool native = false;
  if (game != 0) {
    auto& g = games_[game];
    // The game window is up: load the in-game overlay into its process.
    if (g.inject && !g.native) Inject(game, g, process);
    native = g.native;
  }
  // With the in-game overlay attached, Shift+Tab must reach the game.
  const bool needed = (visible_ && OwnsForeground()) || (game != 0 && !native);
  if (needed && !hotkey_) {
    hotkey_ = RegisterHotKey(host_, kHotkey, MOD_SHIFT | MOD_NOREPEAT, VK_TAB) != FALSE;
    if (!hotkey_ && !hotkey_warned_) { hotkey_warned_ = true; hotkey_error_(); }
  } else if (!needed && hotkey_) {
    UnregisterHotKey(host_, kHotkey);
    hotkey_ = false;
  }
  if (!needed) hotkey_warned_ = false;
}
void GameOverlay::Hotkey() {
  if (visible_ && OwnsForeground()) { Hide(true); return; }
  const auto game = ForegroundGame();
  if (game != 0) SetVisible(game, true);
}
bool GameOverlay::SetVisible(int64_t game, bool visible) {
  if (!visible) {
    if (visible_ && game_ == game) Hide(OwnsForeground());
    return true;
  }
  if (visible_) return game_ == game;
  if (games_.find(game) == games_.end() || ForegroundGame() != game) return false;
  previous_game_ = GetForegroundWindow();
  GetWindowPlacement(host_, &saved_);
  style_ = GetWindowLongPtr(host_, GWL_STYLE);
  ex_style_ = GetWindowLongPtr(host_, GWL_EXSTYLE);
  was_visible_ = IsWindowVisible(host_) != FALSE;
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(MONITORINFO);
  GetMonitorInfo(MonitorFromWindow(previous_game_, MONITOR_DEFAULTTONEAREST), &monitor);
  const int width = std::min(1120L, monitor.rcWork.right - monitor.rcWork.left);
  const int height = std::min(780L, monitor.rcWork.bottom - monitor.rcWork.top);
  SetWindowLongPtr(host_, GWL_STYLE, (style_ & ~(WS_CAPTION | WS_THICKFRAME)) | WS_POPUP);
  SetWindowLongPtr(host_, GWL_EXSTYLE, (ex_style_ & ~WS_EX_APPWINDOW) | WS_EX_TOOLWINDOW);
  visible_ = true;
  game_ = game;
  changed_(true, game);
  ShowWindow(host_, SW_RESTORE);
  SetWindowPos(host_, HWND_TOPMOST,
      monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
      monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2,
      width, height, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
  if (!SetForegroundWindow(host_) && !OwnsForeground()) { Hide(false); return false; }
  return true;
}
void GameOverlay::Hide(bool return_focus) {
  if (!visible_) return;
  visible_ = false;
  SetWindowLongPtr(host_, GWL_STYLE, style_);
  SetWindowLongPtr(host_, GWL_EXSTYLE, ex_style_);
  SetWindowPos(host_, (ex_style_ & WS_EX_TOPMOST) ? HWND_TOPMOST : HWND_NOTOPMOST,
               0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  SetWindowPlacement(host_, &saved_);
  if (!was_visible_) ShowWindow(host_, SW_HIDE);
  changed_(false, game_);
  game_ = 0;
  if (return_focus && IsWindow(previous_game_)) SetForegroundWindow(previous_game_);
  previous_game_ = nullptr;
}
