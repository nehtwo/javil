#pragma once
// What is on screen while recording (the recorder process for videos, the GIF editor for GIFs): a 2px `highlight`
// border around a Region or Desktop target, and the control bar `● REC 00:42  [ STOP ]` styled as a QRush title bar;
// with drawing while recording, `● REC 00:42  [ DRAW ]  [ STOP ]` and the live drawing windows (LiveDraw). Every
// window is excluded from screen capture; one that cannot be is never shown. All windows live on the calling (UI)
// thread.
#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "core/picker_logic.h"  // CaptureTarget
#include "core/theme.h"
#include "recorder/live_draw.h"

namespace javil {

// The control bar's window class. Live drawing finds the bar on its thread by it, to keep its windows off the bar.
inline constexpr wchar_t kRecBarClass[] = L"javil.session.bar";

// Drawing while recording: offered when `enabled` and LiveDraw can be created. `ini` is settings.ini (the tool
// options in [shot]); `sink` takes each new marks snapshot for the recording. `enable_marks` makes the recording's
// marks layer, on this thread, the first time drawing turns on (so a recording nobody draws on never pays for it);
// false withdraws drawing for the rest of the recording: [ DRAW ] goes and the bar is as without drawing.
struct SessionDrawing {
  bool enabled = false;
  std::wstring ini;
  LiveDraw::Sink sink;
  std::function<bool()> enable_marks;
};

class SessionUi {
 public:
  SessionUi();
  ~SessionUi();
  SessionUi(const SessionUi&) = delete;
  SessionUi& operator=(const SessionUi&) = delete;

  // Creates the windows, hidden. `on_stop` runs (on this thread) when [ STOP ] is clicked, or when the bar is closed
  // or destroyed by anything but destroy(); drawing is finished (finish_drawing) first. COM (STA) must be
  // initialised on this thread (the bar draws with Gfx). With drawing off, or LiveDraw failing, the bar is exactly as
  // without drawing.
  void create(const CaptureTarget& target, ThemeId theme, std::function<void()> on_stop,
              SessionDrawing drawing = {});
  // The control bar exists (created and excluded from capture). Without it the recording can only be stopped from
  // the tray.
  bool has_bar() const;
  // Shows the windows; the bar's clock counts from `qpc_start`. The bar redraws every 500 ms while its dot blinks
  // (1 Hz), every second when animations are off: its only timer.
  void show(int64_t qpc_start);
  // Drawing on or off, as [ DRAW ] does; the bar is raised over the overlay. No-op when drawing is not offered,
  // before show(), and while live drawing's colour dialog is open. The first time on, the marks layer is made
  // (SessionDrawing::enable_marks); if that fails, drawing is withdrawn instead.
  void toggle_drawing();
  // Says MARKED in the clock's place for a moment.
  void show_marked();
  // Commits text being typed and hands over the last snapshot (LiveDraw::finish): before the recording stops.
  void finish_drawing();
  // Live drawing's code is on the stack (LiveDraw::in_use): this object must not be deleted until it returns.
  bool in_use() const;
  // Destroys every window. Safe to call twice, and while in_use() (the object itself stays).
  void destroy();

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
