// Keep Pixel in-game overlay.
//
// The launcher loads this DLL into a game it started (and only then). It hooks
// the frame presentation of DirectX 11 and DirectX 12 and draws the Keep Pixel
// panel into the game's own frame, the way the Steam and Discord overlays do:
// it works in exclusive fullscreen too and never takes the game out of focus.
//
// While the panel is open the game gets no mouse or keyboard input.
// Shift+Tab opens and closes it, Esc closes it. Notifications (a friend comes
// online, joins a game) show in the corner while playing.
//
// What to show comes from the launcher through a file mapping, see
// overlay_shared.h. Vulkan and OpenGL games keep the launcher's window overlay.

#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_dx12.h"
#include "imgui_impl_win32.h"
#include "overlay_shared.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace kpo = keep_pixel_overlay;

namespace {

// ---------------------------------------------------------------- logging --

void Log(const char* format, ...) {
  wchar_t dir[MAX_PATH];
  if (!GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH)) return;
  std::wstring path = std::wstring(dir) + L"\\KeepPixel";
  CreateDirectoryW(path.c_str(), nullptr);
  path += L"\\overlay.log";
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"a") != 0 || !f) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  fprintf(f, "%02d:%02d:%02d [%lu] ", t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId());
  va_list args;
  va_start(args, format);
  vfprintf(f, format, args);
  va_end(args);
  fputc('\n', f);
  fclose(f);
}

// ------------------------------------------------------------ shared data --

kpo::Shared* g_shared = nullptr;
LONG g_sequence = -1;

struct Friend {
  std::string name, status, label;
};
struct Notice {
  std::string id, title, body;
  double shown = -1;  // Seconds since start when it first showed.
};
std::string g_player = "Игрок", g_handle, g_game = "Игра";
std::vector<Friend> g_friends;
std::vector<Notice> g_notices;
std::set<std::string> g_seen;

std::vector<std::string> Split(const std::string& line, char by) {
  std::vector<std::string> out;
  size_t start = 0;
  for (;;) {
    const size_t at = line.find(by, start);
    out.push_back(line.substr(start, at == std::string::npos ? std::string::npos : at - start));
    if (at == std::string::npos) break;
    start = at + 1;
  }
  return out;
}

// Lines, tab separated:
//   P  name  handle          the player
//   G  title                 the game
//   F  name  status  label   a friend (status: online, in_game, away, offline)
//   N  id  title  body       a notification, shown once per id
void ReadShared() {
  if (!g_shared) return;
  const LONG seq = InterlockedCompareExchange(&g_shared->sequence, 0, 0);
  if (seq == g_sequence || (seq & 1)) return;  // Odd: the launcher is writing.
  const uint32_t length = min(g_shared->length, kpo::kTextSize);
  std::string text(g_shared->text, length);
  if (InterlockedCompareExchange(&g_shared->sequence, 0, 0) != seq) return;
  g_sequence = seq;
  g_friends.clear();
  for (const auto& line : Split(text, '\n')) {
    const auto f = Split(line, '\t');
    if (f.empty() || f[0].empty()) continue;
    if (f[0] == "P" && f.size() >= 3) {
      g_player = f[1];
      g_handle = f[2];
    } else if (f[0] == "G" && f.size() >= 2) {
      g_game = f[1];
    } else if (f[0] == "F" && f.size() >= 4) {
      g_friends.push_back({f[1], f[2], f[3]});
    } else if (f[0] == "N" && f.size() >= 4 && g_seen.insert(f[1]).second) {
      g_notices.push_back({f[1], f[2], f[3]});
    }
  }
}

void Tell(kpo::Event event) {
  if (g_shared && g_shared->launcher) {
    PostMessageW(reinterpret_cast<HWND>(g_shared->launcher), kpo::kMessage,
                 GetCurrentProcessId(), event);
  }
}

// ------------------------------------------------------------------ state --

using Present_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT,
                                               const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffers_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT,
                                                    DXGI_FORMAT, UINT);
using Execute_t = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

Present_t g_present = nullptr;
Present1_t g_present1 = nullptr;
ResizeBuffers_t g_resize = nullptr;
Execute_t g_execute = nullptr;

std::mutex g_lock;
thread_local bool t_inside = false;
const auto g_start = std::chrono::steady_clock::now();

double Now() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
}

HWND g_window = nullptr;
WNDPROC g_game_proc = nullptr;
bool g_visible = false, g_ready = false, g_failed = false, g_dx12 = false, g_hotkey_down = false;
bool g_esc_down = false, g_attached_told = false;
IDXGISwapChain* g_chain = nullptr;  // The one we draw on (not owned).

// DirectX 11
ID3D11Device* g_d11 = nullptr;
ID3D11DeviceContext* g_d11_context = nullptr;

// DirectX 12
ID3D12Device* g_d12 = nullptr;
ID3D12CommandQueue* g_queue = nullptr;  // Captured from the game.
ID3D12DescriptorHeap* g_rtv_heap = nullptr;
ID3D12DescriptorHeap* g_srv_heap = nullptr;
ID3D12GraphicsCommandList* g_list = nullptr;
ID3D12Fence* g_fence = nullptr;
HANDLE g_fence_event = nullptr;
UINT64 g_fence_value = 0;
struct Frame {
  ID3D12CommandAllocator* allocator = nullptr;
  ID3D12Resource* target = nullptr;
  D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
  UINT64 fence = 0;
};
std::vector<Frame> g_frames;

template <typename T>
void Release(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

// ------------------------------------------------------------------ input --

bool IsInput(UINT msg) {
  return (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
         (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || msg == WM_INPUT ||
         msg == WM_MOUSEHOVER || msg == WM_MOUSELEAVE || msg == WM_NCMOUSEMOVE;
}

void SetVisible(bool visible) {
  if (visible == g_visible) return;
  g_visible = visible;
  if (g_shared) InterlockedExchange(&g_shared->visible, visible ? 1 : 0);
  if (visible) ClipCursor(nullptr);
  Tell(visible ? kpo::kOpened : kpo::kClosed);
}

// Key presses seen by the window between frames: a quick tap at a low frame
// rate can be over before the next frame polls the keyboard.
std::atomic<bool> g_toggle_request{false}, g_close_request{false};

LRESULT CALLBACK GameProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lparam & (1 << 30))) {
    if (wparam == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000)) {
      g_toggle_request = true;
      return 0;  // Shift+Tab belongs to the overlay.
    }
    if (wparam == VK_ESCAPE && g_visible) {
      g_close_request = true;
      return 0;
    }
  }
  if (g_visible && g_ready) {
    ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
    if (msg == WM_SETCURSOR) {
      SetCursor(nullptr);  // ImGui draws its own cursor in the frame.
      return TRUE;
    }
    // The game must not move, shoot or steer while the panel is open.
    if (IsInput(msg)) return msg == WM_INPUT ? DefWindowProcW(hwnd, msg, wparam, lparam) : 0;
  }
  return CallWindowProcW(g_game_proc, hwnd, msg, wparam, lparam);
}

// ----------------------------------------------------------------- styling --

ImU32 Color(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
const ImVec4 kBg(10 / 255.f, 11 / 255.f, 18 / 255.f, 0.97f);
const ImVec4 kRaised(27 / 255.f, 29 / 255.f, 42 / 255.f, 1.f);
const ImVec4 kLine(43 / 255.f, 45 / 255.f, 64 / 255.f, 1.f);
const ImVec4 kViolet(120 / 255.f, 102 / 255.f, 234 / 255.f, 1.f);
const ImVec4 kBlue(42 / 255.f, 75 / 255.f, 186 / 255.f, 1.f);
const ImVec4 kLilac(169 / 255.f, 157 / 255.f, 255 / 255.f, 1.f);
const ImVec4 kMuted(150 / 255.f, 154 / 255.f, 178 / 255.f, 1.f);
const ImVec4 kOnline(74 / 255.f, 222 / 255.f, 128 / 255.f, 1.f);

float g_scale = 1.f;
ImFont* g_font = nullptr;
ImFont* g_title = nullptr;

void Style() {
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowRounding = 20;
  s.ChildRounding = 14;
  s.FrameRounding = 12;
  s.PopupRounding = 12;
  s.TabRounding = 10;
  s.WindowBorderSize = 1;
  s.FrameBorderSize = 0;
  s.TabBarBorderSize = 0;
  s.TabBarOverlineSize = 0;
  s.WindowPadding = ImVec2(24, 22);
  s.ItemSpacing = ImVec2(10, 10);
  s.FramePadding = ImVec2(14, 9);
  auto* c = s.Colors;
  c[ImGuiCol_WindowBg] = kBg;
  c[ImGuiCol_ChildBg] = ImVec4(18 / 255.f, 19 / 255.f, 28 / 255.f, 1.f);
  c[ImGuiCol_Border] = kLine;
  c[ImGuiCol_Text] = ImVec4(0.95f, 0.95f, 0.98f, 1.f);
  c[ImGuiCol_TextDisabled] = kMuted;
  c[ImGuiCol_Button] = kRaised;
  c[ImGuiCol_ButtonHovered] = ImVec4(kViolet.x, kViolet.y, kViolet.z, 0.55f);
  c[ImGuiCol_ButtonActive] = kViolet;
  c[ImGuiCol_Tab] = kRaised;
  c[ImGuiCol_TabHovered] = ImVec4(kViolet.x, kViolet.y, kViolet.z, 0.6f);
  c[ImGuiCol_TabSelected] = kViolet;
  c[ImGuiCol_TabSelectedOverline] = kLilac;
  c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ScrollbarGrab] = kLine;
  c[ImGuiCol_Separator] = kLine;
}

void Fonts(float height) {
  ImGuiIO& io = ImGui::GetIO();
  io.Fonts->Clear();
  g_scale = max(1.05f, min(2.2f, height / 1000.f));
  ImFontConfig config;
  config.OversampleH = 2;
  // Latin, Cyrillic, punctuation (dashes, quotes, ellipsis), arrows, ₽.
  static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0400, 0x052F, 0x2000, 0x206F,
                                   0x20A0, 0x20CF, 0x2100, 0x21FF, 0x2600, 0x26FF, 0};
  wchar_t windows[MAX_PATH];
  GetWindowsDirectoryW(windows, MAX_PATH);
  char path[MAX_PATH * 3];
  WideCharToMultiByte(CP_UTF8, 0, (std::wstring(windows) + L"\\Fonts\\segoeui.ttf").c_str(), -1,
                      path, sizeof(path), nullptr, nullptr);
  char bold[MAX_PATH * 3];
  WideCharToMultiByte(CP_UTF8, 0, (std::wstring(windows) + L"\\Fonts\\segoeuib.ttf").c_str(), -1,
                      bold, sizeof(bold), nullptr, nullptr);
  g_font = io.Fonts->AddFontFromFileTTF(path, 18.f * g_scale, &config, ranges);
  if (!g_font) g_font = io.Fonts->AddFontDefault();
  g_title = io.Fonts->AddFontFromFileTTF(bold, 26.f * g_scale, &config, ranges);
  if (!g_title) g_title = g_font;
  ImGui::GetStyle() = ImGuiStyle();
  Style();
  ImGui::GetStyle().ScaleAllSizes(g_scale);
}

// --------------------------------------------------------------------- UI --

ImVec4 StatusColor(const std::string& status) {
  if (status == "in_game") return kLilac;
  if (status == "online") return kOnline;
  if (status == "away") return ImVec4(0.98f, 0.75f, 0.3f, 1.f);
  return kMuted;
}

// A round badge with the first letter, in place of a picture.
void Initial(ImDrawList* draw, ImVec2 at, float size, const std::string& name, ImU32 ring) {
  const ImVec2 center(at.x + size / 2, at.y + size / 2);
  draw->AddCircleFilled(center, size / 2, Color(42, 75, 186));
  draw->AddCircleFilled(center, size / 2 - 2 * g_scale, Color(80, 70, 190));
  if (ring) draw->AddCircle(center, size / 2 + 1.5f * g_scale, ring, 0, 2.5f * g_scale);
  std::string letter;
  if (!name.empty()) {
    const unsigned char c = name[0];
    const size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    letter = name.substr(0, n);
  }
  const float font = size * 0.46f;
  const ImVec2 text = g_title->CalcTextSizeA(font, FLT_MAX, 0, letter.c_str());
  draw->AddText(g_title, font, ImVec2(center.x - text.x / 2, center.y - text.y / 2), Color(255, 255, 255),
                letter.c_str());
}

std::string Clock() {
  SYSTEMTIME t;
  GetLocalTime(&t);
  char buf[16];
  sprintf_s(buf, "%02d:%02d", t.wHour, t.wMinute);
  return buf;
}

std::string Session() {
  const int minutes = static_cast<int>(Now() / 60);
  char buf[64];
  if (minutes < 60) {
    sprintf_s(buf, "%d мин", minutes);
  } else {
    sprintf_s(buf, "%d ч %d мин", minutes / 60, minutes % 60);
  }
  return buf;
}

void DrawToasts(const ImVec2& display) {
  const double now = Now();
  float y = 24 * g_scale;
  ImDrawList* draw = ImGui::GetForegroundDrawList();
  int shown = 0;
  for (auto& n : g_notices) {
    if (n.shown < 0) {
      if (shown >= 3) break;
      n.shown = now;
    }
    const double age = now - n.shown;
    if (age > 5.0) continue;
    ++shown;
    const float alpha = static_cast<float>(min(1.0, min(age / 0.25, (5.0 - age) / 0.5)));
    const float w = 360 * g_scale, h = 78 * g_scale;
    const float slide = (1 - alpha) * 40 * g_scale;
    const ImVec2 a(display.x - w - 24 * g_scale + slide, y), b(a.x + w, a.y + h);
    draw->AddRectFilled(a, b, Color(14, 15, 24, static_cast<int>(240 * alpha)), 16 * g_scale);
    draw->AddRect(a, b, Color(120, 102, 234, static_cast<int>(200 * alpha)), 16 * g_scale, 0,
                  1.5f * g_scale);
    const bool trophy = n.title.find("Достижение") != std::string::npos;
    if (trophy) {
      const float r = 22 * g_scale;
      const ImVec2 c(a.x + 14 * g_scale + r, a.y + 17 * g_scale + r);
      draw->AddCircleFilled(c, r, Color(242, 193, 78));
      // A five-pointed star, drawn: no font needed.
      ImVec2 points[10];
      for (int i = 0; i < 10; ++i) {
        const float angle = -1.5707963f + i * 0.6283185f;
        const float radius = (i % 2 ? 0.38f : 0.78f) * r;
        points[i] = ImVec2(c.x + cosf(angle) * radius, c.y + sinf(angle) * radius);
      }
      for (int i = 0; i < 10; i += 2) {  // Concave: fill as five triangles plus the centre.
        draw->AddTriangleFilled(points[(i + 9) % 10], points[i], points[i + 1], Color(60, 40, 8));
      }
      ImVec2 inner[5] = {points[1], points[3], points[5], points[7], points[9]};
      draw->AddConvexPolyFilled(inner, 5, Color(60, 40, 8));
    } else {
      Initial(draw, ImVec2(a.x + 14 * g_scale, a.y + 17 * g_scale), 44 * g_scale, n.title, 0);
    }
    draw->AddText(g_title, 19 * g_scale, ImVec2(a.x + 70 * g_scale, a.y + 14 * g_scale),
                  Color(255, 255, 255, static_cast<int>(255 * alpha)), n.title.c_str());
    draw->AddText(g_font, 16 * g_scale, ImVec2(a.x + 70 * g_scale, a.y + 42 * g_scale),
                  Color(169, 157, 255, static_cast<int>(255 * alpha)), n.body.c_str());
    y += h + 10 * g_scale;
  }
  // Forget notifications that are done.
  while (!g_notices.empty() && g_notices.front().shown >= 0 && now - g_notices.front().shown > 5.0)
    g_notices.erase(g_notices.begin());
}

bool HasToasts() {
  const double now = Now();
  for (const auto& n : g_notices)
    if (n.shown < 0 || now - n.shown <= 5.0) return true;
  return false;
}

void DrawPanel(const ImVec2& display) {
  // The game dims behind the panel.
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), display, Color(5, 6, 12, 170));

  const ImVec2 size(min(display.x - 48 * g_scale, 980 * g_scale),
                    min(display.y - 48 * g_scale, 640 * g_scale));
  ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::Begin("Keep Pixel", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
  ImDrawList* draw = ImGui::GetWindowDrawList();

  // Header: the player, the game, the session and the clock.
  const ImVec2 top = ImGui::GetCursorScreenPos();
  Initial(draw, top, 56 * g_scale, g_player, Color(120, 102, 234));
  ImGui::SetCursorScreenPos(ImVec2(top.x + 72 * g_scale, top.y));
  ImGui::BeginGroup();
  ImGui::PushFont(g_title);
  ImGui::TextUnformatted(g_player.c_str());
  ImGui::PopFont();
  ImGui::TextColored(kMuted, "%s%s%s · в игре %s", g_handle.empty() ? "" : "@",
                     g_handle.c_str(), g_handle.empty() ? "" : " ", Session().c_str());
  ImGui::EndGroup();
  const std::string clock = Clock();
  ImGui::PushFont(g_title);
  const ImVec2 clock_size = ImGui::CalcTextSize(clock.c_str());
  ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + size.x - clock_size.x - 24 * g_scale, top.y));
  ImGui::TextUnformatted(clock.c_str());
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(ImVec2(top.x, top.y + 70 * g_scale));
  ImGui::TextColored(kLilac, "%s", g_game.c_str());
  ImGui::Separator();

  const float footer = 56 * g_scale;
  if (ImGui::BeginTabBar("tabs")) {
    if (ImGui::BeginTabItem("  Друзья  ")) {
      ImGui::BeginChild("friends", ImVec2(0, -footer), ImGuiChildFlags_None);
      int online = 0;
      for (const auto& f : g_friends)
        if (f.status != "offline") ++online;
      ImGui::TextColored(kMuted, "В сети: %d из %d", online, static_cast<int>(g_friends.size()));
      ImGui::Spacing();
      if (g_friends.empty()) {
        ImGui::TextColored(kMuted, "Друзей пока нет. Найти их можно в Keep Pixel, раздел «Друзья».");
      }
      for (const auto& f : g_friends) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float row = 58 * g_scale;
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::InvisibleButton(("##" + f.name).c_str(), ImVec2(width, row));
        ImDrawList* d = ImGui::GetWindowDrawList();
        if (ImGui::IsItemHovered())
          d->AddRectFilled(at, ImVec2(at.x + width, at.y + row), Color(27, 29, 42), 14 * g_scale);
        const ImVec4 sc = StatusColor(f.status);
        Initial(d, ImVec2(at.x + 10 * g_scale, at.y + 9 * g_scale), 40 * g_scale, f.name,
                f.status == "offline" ? 0 : ImGui::ColorConvertFloat4ToU32(sc));
        d->AddText(ImVec2(at.x + 64 * g_scale, at.y + 9 * g_scale),
                   f.status == "offline" ? Color(160, 162, 180) : Color(245, 245, 250),
                   f.name.c_str());
        d->AddText(ImVec2(at.x + 64 * g_scale, at.y + 31 * g_scale),
                   ImGui::ColorConvertFloat4ToU32(sc), f.label.c_str());
      }
      ImGui::EndChild();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Уведомления  ")) {
      ImGui::BeginChild("notices", ImVec2(0, -footer), ImGuiChildFlags_None);
      if (g_notices.empty()) {
        ImGui::TextColored(kMuted, "Новых уведомлений нет.");
        ImGui::TextColored(kMuted, "Здесь появятся друзья, зашедшие в сеть, и приглашения.");
      }
      for (auto it = g_notices.rbegin(); it != g_notices.rend(); ++it) {
        ImGui::PushFont(g_title);
        ImGui::TextUnformatted(it->title.c_str());
        ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
        ImGui::TextWrapped("%s", it->body.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
      }
      ImGui::EndChild();
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }

  // Footer.
  ImGui::Separator();
  ImGui::PushStyleColor(ImGuiCol_Button, kBlue);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kViolet);
  if (ImGui::Button("Вернуться в игру")) SetVisible(false);
  ImGui::PopStyleColor(2);
  ImGui::SameLine();
  if (ImGui::Button("Открыть Keep Pixel")) {
    SetVisible(false);
    Tell(kpo::kOpenLauncher);
  }
  ImGui::SameLine();
  const char* hint = "Shift+Tab или Esc — закрыть";
  ImGui::SetCursorPosX(size.x - ImGui::CalcTextSize(hint).x - 24 * g_scale);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(kMuted, "%s", hint);
  ImGui::End();
}

// One frame of the overlay. Returns false when there is nothing to draw.
bool BuildFrame(float width, float height) {
  ReadShared();
  // Shift+Tab toggles, Esc closes; only while the game has the focus.
  const bool focused = GetForegroundWindow() == g_window;
  const bool combo = focused && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && (GetAsyncKeyState(VK_TAB) & 0x8000);
  const bool toggle = g_toggle_request.exchange(false);
  if ((combo && !g_hotkey_down) || (toggle && !g_hotkey_down)) SetVisible(!g_visible);
  g_hotkey_down = combo;
  const bool esc = focused && (GetAsyncKeyState(VK_ESCAPE) & 0x8000);
  if (((esc && !g_esc_down) || g_close_request.exchange(false)) && g_visible) SetVisible(false);
  g_esc_down = esc;
  if (!g_visible && !HasToasts()) return false;
  if (g_visible) ClipCursor(nullptr);  // Games clip the cursor every frame.

  ImGui_ImplWin32_NewFrame();
  ImGuiIO& io = ImGui::GetIO();
  // The back buffer can differ from the window (render scale, fullscreen):
  // draw in back buffer pixels and map the mouse there.
  RECT client{};
  GetClientRect(g_window, &client);
  const float cw = static_cast<float>(max(1L, client.right - client.left));
  const float ch = static_cast<float>(max(1L, client.bottom - client.top));
  if (io.MousePos.x != -FLT_MAX) {
    io.MousePos.x *= width / cw;
    io.MousePos.y *= height / ch;
  }
  io.DisplaySize = ImVec2(width, height);
  io.MouseDrawCursor = g_visible;
  ImGui::NewFrame();
  if (g_visible) {
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(4, 5, 10, 170));
    DrawPanel(io.DisplaySize);
  } else {
    DrawToasts(io.DisplaySize);  // Over the panel they would hide it.
  }
  ImGui::Render();
  return true;
}

// Typeless back buffers need a typed view.
DXGI_FORMAT Typed(DXGI_FORMAT f) {
  switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
  }
}

// ------------------------------------------------------------- self-test --
// KEEP_PIXEL_OVERLAY_SELFTEST=<folder>: after attaching, save a frame with
// the toasts, open the panel, save a frame with it and close it again. For
// checking the overlay on machines nobody looks at (CI, a locked desktop).

std::wstring g_selftest;
int g_selftest_frame = -1;

void SaveBmp(const wchar_t* name, const uint8_t* data, UINT pitch, UINT w, UINT h, DXGI_FORMAT format) {
  const bool bgra = format == DXGI_FORMAT_B8G8R8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                    format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
  const bool rgba = format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                    format == DXGI_FORMAT_R8G8B8A8_TYPELESS;
  if (!bgra && !rgba) { Log("selftest: format %d not saved", format); return; }
  const std::wstring path = g_selftest + L"\\" + name;
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return;
  const UINT stride = (w * 3 + 3) & ~3u;
  BITMAPINFOHEADER bi{sizeof(bi), static_cast<LONG>(w), -static_cast<LONG>(h), 1, 24, BI_RGB};
  BITMAPFILEHEADER bf{0x4D42, static_cast<DWORD>(sizeof(bf) + sizeof(bi) + stride * h), 0, 0, sizeof(bf) + sizeof(bi)};
  fwrite(&bf, sizeof(bf), 1, f);
  fwrite(&bi, sizeof(bi), 1, f);
  std::vector<uint8_t> row(stride, 0);
  for (UINT y = 0; y < h; ++y) {
    const uint8_t* src = data + static_cast<size_t>(y) * pitch;
    for (UINT x = 0; x < w; ++x) {
      row[x * 3 + 0] = src[x * 4 + (bgra ? 0 : 2)];
      row[x * 3 + 1] = src[x * 4 + 1];
      row[x * 3 + 2] = src[x * 4 + (bgra ? 2 : 0)];
    }
    fwrite(row.data(), stride, 1, f);
  }
  fclose(f);
  Log("selftest: saved %ls", name);
}

// ------------------------------------------------------------- DirectX 11 --

bool Init11(IDXGISwapChain* chain) {
  if (FAILED(chain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&g_d11)))) return false;
  g_d11->GetImmediateContext(&g_d11_context);
  return ImGui_ImplDX11_Init(g_d11, g_d11_context);
}

void Render11(IDXGISwapChain* chain) {
  ID3D11Texture2D* back = nullptr;
  if (FAILED(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return;
  D3D11_TEXTURE2D_DESC desc{};
  back->GetDesc(&desc);
  ImGui_ImplDX11_NewFrame();
  if (!BuildFrame(static_cast<float>(desc.Width), static_cast<float>(desc.Height))) {
    back->Release();
    return;
  }
  ID3D11RenderTargetView* rtv = nullptr;
  D3D11_RENDER_TARGET_VIEW_DESC view{};
  // sRGB back buffers are viewed as sRGB so the colours match the launcher.
  view.Format = Typed(desc.Format);
  view.ViewDimension = desc.SampleDesc.Count > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
  if (SUCCEEDED(g_d11->CreateRenderTargetView(back, &view, &rtv))) {
    ID3D11RenderTargetView* old_rtv = nullptr;
    ID3D11DepthStencilView* old_dsv = nullptr;
    g_d11_context->OMGetRenderTargets(1, &old_rtv, &old_dsv);
    g_d11_context->OMSetRenderTargets(1, &rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_d11_context->OMSetRenderTargets(1, &old_rtv, old_dsv);
    Release(old_rtv);
    Release(old_dsv);
    rtv->Release();
  }
  back->Release();
}

void Snapshot11(IDXGISwapChain* chain, const wchar_t* name) {
  ID3D11Texture2D* back = nullptr;
  if (FAILED(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return;
  D3D11_TEXTURE2D_DESC desc{};
  back->GetDesc(&desc);
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.MiscFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  ID3D11Texture2D* copy = nullptr;
  if (desc.SampleDesc.Count == 1 && SUCCEEDED(g_d11->CreateTexture2D(&desc, nullptr, &copy))) {
    g_d11_context->CopyResource(copy, back);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (SUCCEEDED(g_d11_context->Map(copy, 0, D3D11_MAP_READ, 0, &map))) {
      SaveBmp(name, static_cast<const uint8_t*>(map.pData), map.RowPitch, desc.Width, desc.Height, desc.Format);
      g_d11_context->Unmap(copy, 0);
    }
    copy->Release();
  }
  back->Release();
}

// ------------------------------------------------------------- DirectX 12 --

void ReleaseFrames12() {
  if (g_fence && g_queue) {
    // Let the GPU finish with our command lists before the buffers go.
    g_queue->Signal(g_fence, ++g_fence_value);
    if (g_fence->GetCompletedValue() < g_fence_value) {
      g_fence->SetEventOnCompletion(g_fence_value, g_fence_event);
      WaitForSingleObject(g_fence_event, 2000);
    }
  }
  for (auto& f : g_frames) Release(f.target);
}

bool Frames12(IDXGISwapChain* chain) {
  DXGI_SWAP_CHAIN_DESC desc{};
  chain->GetDesc(&desc);
  const UINT count = max(1u, desc.BufferCount);
  if (g_frames.size() != count) {
    for (auto& f : g_frames) {
      Release(f.allocator);
      Release(f.target);
    }
    g_frames.assign(count, Frame{});
    Release(g_rtv_heap);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = count;
    if (FAILED(g_d12->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&g_rtv_heap)))) return false;
    const UINT step = g_d12->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE handle = g_rtv_heap->GetCPUDescriptorHandleForHeapStart();
    for (auto& f : g_frames) {
      if (FAILED(g_d12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.allocator))))
        return false;
      f.rtv = handle;
      handle.ptr += step;
    }
  }
  for (UINT i = 0; i < count; ++i) {
    if (g_frames[i].target) continue;
    if (FAILED(chain->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].target)))) return false;
    D3D12_RENDER_TARGET_VIEW_DESC view{};
    view.Format = Typed(g_frames[i].target->GetDesc().Format);
    view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    g_d12->CreateRenderTargetView(g_frames[i].target, &view, g_frames[i].rtv);
  }
  return true;
}

bool Init12(IDXGISwapChain* chain) {
  if (FAILED(chain->GetDevice(IID_PPV_ARGS(&g_d12)))) return false;
  if (!g_queue) return false;  // Not seen yet: try again next frame.
  DXGI_SWAP_CHAIN_DESC desc{};
  chain->GetDesc(&desc);
  D3D12_DESCRIPTOR_HEAP_DESC heap{};
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  heap.NumDescriptors = 1;
  heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(g_d12->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&g_srv_heap)))) return false;
  if (FAILED(g_d12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) return false;
  g_fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!Frames12(chain)) return false;
  if (FAILED(g_d12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frames[0].allocator, nullptr,
                                      IID_PPV_ARGS(&g_list))))
    return false;
  g_list->Close();
  ImGui_ImplDX12_InitInfo info;
  info.Device = g_d12;
  info.CommandQueue = g_queue;
  info.NumFramesInFlight = static_cast<int>(g_frames.size());
  info.RTVFormat = Typed(desc.BufferDesc.Format);
  info.SrvDescriptorHeap = g_srv_heap;
  info.LegacySingleSrvCpuDescriptor = g_srv_heap->GetCPUDescriptorHandleForHeapStart();
  info.LegacySingleSrvGpuDescriptor = g_srv_heap->GetGPUDescriptorHandleForHeapStart();
  return ImGui_ImplDX12_Init(&info);
}

void Render12(IDXGISwapChain* chain) {
  IDXGISwapChain3* chain3 = nullptr;
  if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&chain3)))) return;
  const UINT index = chain3->GetCurrentBackBufferIndex();
  chain3->Release();
  if (!Frames12(chain) || index >= g_frames.size()) return;
  Frame& frame = g_frames[index];
  D3D12_RESOURCE_DESC desc = frame.target->GetDesc();
  ImGui_ImplDX12_NewFrame();
  if (!BuildFrame(static_cast<float>(desc.Width), static_cast<float>(desc.Height))) return;
  if (g_fence->GetCompletedValue() < frame.fence) {
    g_fence->SetEventOnCompletion(frame.fence, g_fence_event);
    WaitForSingleObject(g_fence_event, 1000);
  }
  frame.allocator->Reset();
  g_list->Reset(frame.allocator, nullptr);
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = frame.target;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
  g_list->ResourceBarrier(1, &barrier);
  g_list->OMSetRenderTargets(1, &frame.rtv, FALSE, nullptr);
  g_list->SetDescriptorHeaps(1, &g_srv_heap);
  ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_list);
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  g_list->ResourceBarrier(1, &barrier);
  g_list->Close();
  ID3D12CommandList* lists[] = {g_list};
  g_execute(g_queue, 1, lists);  // The original, not our hook.
  g_queue->Signal(g_fence, ++g_fence_value);
  frame.fence = g_fence_value;
}

void Snapshot12(IDXGISwapChain* chain, const wchar_t* name) {
  IDXGISwapChain3* chain3 = nullptr;
  if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&chain3)))) return;
  const UINT index = chain3->GetCurrentBackBufferIndex();
  chain3->Release();
  if (index >= g_frames.size() || !g_frames[index].target) return;
  Frame& frame = g_frames[index];
  const D3D12_RESOURCE_DESC desc = frame.target->GetDesc();
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  UINT64 bytes = 0;
  g_d12->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
  D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_READBACK};
  D3D12_RESOURCE_DESC buffer{};
  buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  buffer.Width = bytes;
  buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
  buffer.SampleDesc.Count = 1;
  buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  ID3D12Resource* readback = nullptr;
  if (FAILED(g_d12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST,
                                            nullptr, IID_PPV_ARGS(&readback)))) return;
  auto wait = [] {
    g_queue->Signal(g_fence, ++g_fence_value);
    g_fence->SetEventOnCompletion(g_fence_value, g_fence_event);
    WaitForSingleObject(g_fence_event, 2000);
  };
  wait();
  frame.allocator->Reset();
  g_list->Reset(frame.allocator, nullptr);
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = frame.target;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
  g_list->ResourceBarrier(1, &barrier);
  D3D12_TEXTURE_COPY_LOCATION to{readback, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
  to.PlacedFootprint = footprint;
  D3D12_TEXTURE_COPY_LOCATION from{frame.target, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
  from.SubresourceIndex = 0;
  g_list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
  std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
  g_list->ResourceBarrier(1, &barrier);
  g_list->Close();
  ID3D12CommandList* lists[] = {g_list};
  g_execute(g_queue, 1, lists);
  wait();
  frame.fence = g_fence_value;
  void* data = nullptr;
  if (SUCCEEDED(readback->Map(0, nullptr, &data))) {
    SaveBmp(name, static_cast<const uint8_t*>(data) + footprint.Offset, footprint.Footprint.RowPitch,
            static_cast<UINT>(desc.Width), desc.Height, desc.Format);
    readback->Unmap(0, nullptr);
  }
  readback->Release();
}

// ------------------------------------------------------------------ hooks --

void OnPresent(IDXGISwapChain* chain) {
  if (g_failed) return;
  std::lock_guard<std::mutex> lock(g_lock);
  if (!g_ready) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(chain->GetDesc(&desc)) || !desc.OutputWindow) return;
    ID3D12Device* d12 = nullptr;
    g_dx12 = SUCCEEDED(chain->GetDevice(IID_PPV_ARGS(&d12)));
    Release(d12);
    if (g_dx12 && !g_queue) return;  // Wait for the game's command queue.
    g_window = desc.OutputWindow;
    // Some games present to a small helper window first (a splash): wait
    // for the real one.
    RECT r{};
    GetClientRect(g_window, &r);
    if (r.right - r.left < 320 || r.bottom - r.top < 200) return;
    if (!ImGui::GetCurrentContext()) {
      ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
      ImGui_ImplWin32_Init(g_window);
      Fonts(static_cast<float>(desc.BufferDesc.Height ? desc.BufferDesc.Height : r.bottom - r.top));
    }
    const bool ok = g_dx12 ? Init12(chain) : Init11(chain);
    if (!ok) {
      if (g_dx12 && !g_srv_heap) return;  // Retry when the queue shows up.
      Log("renderer init failed (dx12=%d)", g_dx12);
      g_failed = true;
      return;
    }
    g_game_proc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameProc)));
    g_chain = chain;
    g_ready = true;
    if (g_shared) InterlockedExchange(&g_shared->attached, 1);
    Tell(kpo::kAttached);
    Log("attached: %s, %ux%u", g_dx12 ? "DirectX 12" : "DirectX 11", desc.BufferDesc.Width,
        desc.BufferDesc.Height);
    wchar_t folder[MAX_PATH];
    if (GetEnvironmentVariableW(L"KEEP_PIXEL_OVERLAY_SELFTEST", folder, MAX_PATH)) {
      g_selftest = folder;
      g_selftest_frame = 0;
    }
  }
  if (chain != g_chain) return;  // Another swap chain (a tool window, a preview).
  if (g_dx12) {
    Render12(chain);
  } else {
    Render11(chain);
  }
  if (!g_selftest.empty() && g_selftest_frame >= 0) {
    const int frame = ++g_selftest_frame;
    const auto snapshot = [&](const wchar_t* name) {
      if (g_dx12) Snapshot12(chain, name); else Snapshot11(chain, name);
    };
    if (frame == 20) snapshot(g_dx12 ? L"dx12_toast.bmp" : L"dx11_toast.bmp");
    if (frame == 21) SetVisible(true);
    if (frame == 50) snapshot(g_dx12 ? L"dx12_panel.bmp" : L"dx11_panel.bmp");
    if (frame == 51) {
      SetVisible(false);
      g_selftest_frame = -1;
      Log("selftest: done");
    }
  }
}

HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* chain, UINT sync, UINT flags) {
  if (!t_inside && !(flags & DXGI_PRESENT_TEST)) {
    t_inside = true;
    OnPresent(chain);
    const HRESULT hr = g_present(chain, sync, flags);
    t_inside = false;
    return hr;
  }
  return g_present(chain, sync, flags);
}

HRESULT STDMETHODCALLTYPE HookPresent1(IDXGISwapChain1* chain, UINT sync, UINT flags,
                                       const DXGI_PRESENT_PARAMETERS* params) {
  if (!t_inside && !(flags & DXGI_PRESENT_TEST)) {
    t_inside = true;
    OnPresent(chain);
    const HRESULT hr = g_present1(chain, sync, flags, params);
    t_inside = false;
    return hr;
  }
  return g_present1(chain, sync, flags, params);
}

HRESULT STDMETHODCALLTYPE HookResize(IDXGISwapChain* chain, UINT count, UINT width, UINT height,
                                     DXGI_FORMAT format, UINT flags) {
  {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_ready && chain == g_chain) {
      // The game's buffers must have no other references when resized.
      if (g_dx12) {
        ReleaseFrames12();
        for (auto& f : g_frames) Release(f.allocator);
        g_frames.clear();
      }
    }
  }
  const HRESULT hr = g_resize(chain, count, width, height, format, flags);
  if (SUCCEEDED(hr) && g_ready && chain == g_chain && height > 0) {
    std::lock_guard<std::mutex> lock(g_lock);
    // Text stays sharp at the new size.
    Fonts(static_cast<float>(height));
    if (g_dx12) {
      ImGui_ImplDX12_InvalidateDeviceObjects();
      ImGui_ImplDX12_CreateDeviceObjects();
    } else {
      ImGui_ImplDX11_InvalidateDeviceObjects();
      ImGui_ImplDX11_CreateDeviceObjects();
    }
  }
  return hr;
}

void STDMETHODCALLTYPE HookExecute(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
  if (!g_queue) {
    const D3D12_COMMAND_QUEUE_DESC desc = queue->GetDesc();
    if (desc.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
      queue->AddRef();
      g_queue = queue;
    }
  }
  g_execute(queue, count, lists);
}

// Reads the method addresses from throwaway objects: the same code serves
// the game's own swap chains and queues, so hooking it catches them too.
bool InstallHooks() {
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"KeepPixelOverlayProbe";
  RegisterClassExW(&wc);
  HWND probe = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr,
                               nullptr, wc.hInstance, nullptr);
  if (!probe) return false;

  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 2;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = probe;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  IDXGISwapChain* chain = nullptr;
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                             D3D11_SDK_VERSION, &sd, &chain, &device, nullptr, &context);
  if (FAILED(hr)) {
    hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                       D3D11_SDK_VERSION, &sd, &chain, &device, nullptr, &context);
  }
  bool ok = false;
  if (SUCCEEDED(hr)) {
    void** vtable = *reinterpret_cast<void***>(chain);
    ok = MH_CreateHook(vtable[8], reinterpret_cast<void*>(&HookPresent),
                       reinterpret_cast<void**>(&g_present)) == MH_OK &&
         MH_CreateHook(vtable[13], reinterpret_cast<void*>(&HookResize),
                       reinterpret_cast<void**>(&g_resize)) == MH_OK;
    // IDXGISwapChain1::Present1, used by some DirectX 12 games.
    MH_CreateHook(vtable[22], reinterpret_cast<void*>(&HookPresent1),
                  reinterpret_cast<void**>(&g_present1));
  } else {
    Log("probe swap chain failed: 0x%08lx", hr);
  }
  Release(context);
  Release(device);
  Release(chain);

  // DirectX 12: the game's command queue is needed to draw.
  if (HMODULE d3d12 = LoadLibraryW(L"d3d12.dll")) {
    using Create_t = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    auto create = reinterpret_cast<Create_t>(GetProcAddress(d3d12, "D3D12CreateDevice"));
    ID3D12Device* d12 = nullptr;
    if (create && SUCCEEDED(create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d12)))) {
      D3D12_COMMAND_QUEUE_DESC qd{};
      qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
      ID3D12CommandQueue* queue = nullptr;
      if (SUCCEEDED(d12->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) {
        void** vtable = *reinterpret_cast<void***>(queue);
        MH_CreateHook(vtable[10], reinterpret_cast<void*>(&HookExecute),
                      reinterpret_cast<void**>(&g_execute));
        queue->Release();
      }
      d12->Release();
    }
  }
  DestroyWindow(probe);
  UnregisterClassW(wc.lpszClassName, wc.hInstance);
  return ok && MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}

DWORD WINAPI Start(LPVOID) {
  wchar_t name[64];
  kpo::MappingName(GetCurrentProcessId(), name, 64);
  HANDLE mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
  if (mapping) {
    g_shared = static_cast<kpo::Shared*>(MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
                                                       sizeof(kpo::Shared)));
    if (g_shared && (g_shared->magic != kpo::kMagic || g_shared->version != kpo::kVersion)) {
      UnmapViewOfFile(g_shared);
      g_shared = nullptr;
    }
  }
  if (!g_shared) {
    Log("no launcher data, the overlay stays off");
    return 0;
  }
  if (MH_Initialize() != MH_OK || !InstallHooks()) {
    Log("hooks failed");
    return 0;
  }
  Log("hooks installed");
  return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(module);
    // Never pinned out: once hooked, the code must stay for the game's life.
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&DllMain), &self);
    if (HANDLE thread = CreateThread(nullptr, 0, Start, nullptr, 0, nullptr)) CloseHandle(thread);
  }
  return TRUE;
}
