#ifndef RUNNER_GAME_OVERLAY_H_
#define RUNNER_GAME_OVERLAY_H_
#include <windows.h>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>

// The overlay over a running game.
//
// First choice: the in-game overlay. The launcher loads keep_pixel_overlay.dll
// into the game process (the one that owns the game window, which for many
// engines is a child of the started exe). The DLL draws the panel inside the
// game's frames and handles Shift+Tab itself.
//
// Fallback, for games it cannot hook (Vulkan, OpenGL) or that opt out: the
// launcher window shown above a borderless/windowed game, on Shift+Tab.
class GameOverlay {
 public:
  static constexpr UINT_PTR kTimer = 0x4B50;
  static constexpr int kHotkey = 0x4B51;
  // native(game, event): the in-game overlay attached, opened or closed.
  GameOverlay(HWND host, std::function<void(bool, int64_t)> changed,
              std::function<void()> hotkey_error,
              std::function<void(int64_t, const char*)> native);
  ~GameOverlay();
  void Register(int64_t game, DWORD pid, bool inject);
  void Unregister(int64_t game);
  bool SetVisible(int64_t game, bool visible);
  // What the in-game overlay shows (see overlay/overlay.cpp for the format).
  void SetState(int64_t game, const std::string& text);
  void Tick();
  void Hotkey();
  // A message from an in-game overlay.
  void OnOverlayMessage(WPARAM pid, LPARAM event);
  void Close() { Hide(OwnsForeground()); }
  bool visible() const { return visible_; }

 private:
  struct Game {
    DWORD pid = 0;  // The started process.
    bool inject = true;
    bool native = false;  // An in-game overlay is attached.
    std::set<DWORD> injected;  // Processes the DLL was loaded into.
    std::map<DWORD, std::pair<HANDLE, void*>> mappings;
    std::string state;
  };
  int64_t ForegroundGame(DWORD* process = nullptr) const;
  int64_t GameOfProcess(DWORD pid) const;
  bool OwnsForeground() const;
  void Hide(bool return_focus);
  void Inject(int64_t game, Game& g, DWORD pid);
  void Write(Game& g);
  void Forget(Game& g);
  HWND host_, previous_game_ = nullptr;
  WINDOWPLACEMENT saved_{};
  LONG_PTR style_ = 0, ex_style_ = 0;
  bool visible_ = false, hotkey_ = false, was_visible_ = true, hotkey_warned_ = false;
  int64_t game_ = 0;
  std::map<int64_t, Game> games_;
  std::function<void(bool, int64_t)> changed_;
  std::function<void()> hotkey_error_;
  std::function<void(int64_t, const char*)> native_;
};
#endif
