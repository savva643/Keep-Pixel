// Shared between the launcher (runner) and the in-game overlay DLL.
//
// The launcher creates a named file mapping per game process before it loads
// the overlay into that process. It writes what the overlay shows (the player,
// friends, notifications) as plain text lines; the overlay reads them when the
// sequence number changes. The overlay reports back with PostMessage to the
// launcher window. No sockets, no ports, nothing outside this user session.
#ifndef KEEP_PIXEL_OVERLAY_SHARED_H_
#define KEEP_PIXEL_OVERLAY_SHARED_H_

#include <windows.h>
#include <cstdint>

namespace keep_pixel_overlay {

constexpr uint32_t kMagic = 0x4B504F56;  // 'KPOV'
constexpr uint32_t kVersion = 1;
constexpr uint32_t kTextSize = 192 * 1024;

// The launcher window receives this message: wParam = game process id,
// lParam = one of the events below.
constexpr UINT kMessage = WM_APP + 0x4B5;
enum Event : LPARAM {
  kAttached = 1,       // The overlay hooked the game's frames.
  kOpened = 2,         // The player opened the overlay (Shift+Tab).
  kClosed = 3,         // ...and closed it.
  kOpenLauncher = 4,   // «Открыть Keep Pixel» was pressed.
  kUnsupported = 5,    // The game draws with an API the overlay cannot hook.
};

struct Shared {
  uint32_t magic;
  uint32_t version;
  uint64_t launcher;        // HWND of the launcher window.
  volatile LONG sequence;   // Bumped after every text update.
  volatile LONG attached;   // Set by the overlay once hooked.
  volatile LONG visible;    // Set by the overlay while open.
  uint32_t length;          // Bytes used in text.
  char text[kTextSize];     // UTF-8 lines, see overlay.cpp for the format.
};

// Local\KeepPixel.Overlay.<pid>
inline void MappingName(DWORD pid, wchar_t* out, size_t size) {
  swprintf_s(out, size, L"Local\\KeepPixel.Overlay.%lu", static_cast<unsigned long>(pid));
}

}  // namespace keep_pixel_overlay

#endif
