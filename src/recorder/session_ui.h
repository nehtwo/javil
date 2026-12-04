#pragma once
// What is on screen while recording, recorder process only: a 2px `highlight` border around a Region or
// Desktop target, and the control bar `● REC 00:42  [ STOP ]` styled as a QRush title bar. Every window is excluded
// from screen capture; one that cannot be is never shown. All windows live on the calling (UI) thread.
#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>

#include "core/picker_logic.h"  // CaptureTarget
#include "core/theme.h"

namespace javil {

// The control bar's window class. Live drawing finds the bar on its thread by it, to keep its windows off the bar.
inline constexpr wchar_t kRecBarClass[] = L"javil.session.bar";

class SessionUi {
 public:
  SessionUi();
  ~SessionUi();
  SessionUi(const SessionUi&) = delete;
  SessionUi& operator=(const SessionUi&) = delete;

  // Creates the windows, hidden. `on_stop` runs (on this thread) when [ STOP ] is clicked, or when the bar is closed
  // or destroyed by anything but destroy(). COM (STA) must be
  // initialised on this thread (the bar draws with Gfx).
  void create(const CaptureTarget& target, ThemeId theme, std::function<void()> on_stop);
  // The control bar exists (created and excluded from capture). Without it the recording can only be stopped from
  // the tray.
  bool has_bar() const;
  // Shows the windows; the bar's clock counts from `qpc_start`. The bar redraws every 500 ms while its dot blinks
  // (1 Hz), every second when animations are off: its only timer.
  void show(int64_t qpc_start);
  // Destroys every window. Safe to call twice.
  void destroy();

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
