#pragma once
// Pure parts of the recording session: the control bar's text and blink, and the result the recorder sends
// the tray.
#include <cstdint>
#include <string>
#include <string_view>

#include "core/ipc.h"
#include "core/picker_logic.h"  // CaptureTarget
#include "core/resolution.h"

namespace javil {

// `REC 00:42` (format_duration of the elapsed time). The bar reads `● REC 00:42  [ STOP ]`; the dot is drawn. With
// drawing while recording on it reads `● REC 00:42  [ DRAW ]  [ STOP ]`.
std::wstring control_bar_label(int64_t elapsed_ms);
// MARKED in the label's place, as long as it, so that nothing beside it moves.
std::wstring control_bar_marked(const std::wstring& label);
std::wstring control_bar_stop_label();  // `[ STOP ]`
std::wstring control_bar_draw_label();  // `[ DRAW ]`
// The bar's text before `[ STOP ]`, after the time: `[ DRAW ]  ` when drawing is offered, nothing when it never was,
// and as many blanks when it was withdrawn mid-recording, so `[ STOP ]` stays where the user last saw it.
std::wstring control_bar_draw_part(bool offered, bool withdrawn);
// The dot blinks at 1 Hz: on for 500 ms, off for 500 ms; always on when animations are off.
bool rec_dot_on(int64_t elapsed_ms, bool animate);
// Milliseconds from `elapsed_ms` to the bar's next redraw, its only timer: the next 500 ms step while the dot blinks
// (whole seconds fall on these steps, so the clock text stays exact), else the next whole second.
unsigned ms_to_next_tick(int64_t elapsed_ms, bool animate);
// Length of a constant-frame-rate clip of `frames` frames.
int64_t clip_duration_ms(int64_t frames, int fps);

// The picker was cancelled: ok=0, no path, no warnings (the tray stays silent).
RecordResultMsg cancelled_result();
// Nothing usable was saved: ok=0 and RecorderFailed added to `warnings`, so the tray shows RECORDING FAILED.
RecordResultMsg failed_result(uint32_t warnings, std::wstring_view path);
RecordResultMsg saved_result(std::wstring_view path, uint32_t warnings, int64_t duration_ms, uint64_t bytes,
                             EncodeChoice choice);

// Drawing while recording. Marks are in the recorded content's pixels; this is where content pixel (0,0) is on
// screen: target.rect's top-left, or in Window mode `window_bounds` top-left (the window's
// client area on the screen, which is what window capture records).
PointI drawing_origin(const CaptureTarget& t, RectI window_bounds);
// The area the live toolbar is placed against: the part of the recorded `area` on `monitor` (the REC bar's), or the
// whole monitor when the area is not on it.
RectI live_toolbar_area(RectI area, RectI monitor);
// Where the keyboard goes when drawing ends. `ours` is whether the overlay or the toolbar has it now; `before_alive`
// whether the window that had it before drawing still exists. Stay: the user moved on to another window, leave it
// there. Before: back to that window. Next: on to another window (never left on the click-through overlay, which
// would swallow every key).
enum class KeyboardTo { Stay, Before, Next };
KeyboardTo keyboard_after_drawing(bool ours, bool before_alive);

}  // namespace javil
