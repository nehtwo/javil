#pragma once
// Pure parts of the recording session: the control bar's text and blink, and the result the recorder sends
// the tray.
#include <cstdint>
#include <string>
#include <string_view>

#include "core/ipc.h"
#include "core/resolution.h"

namespace javil {

// `REC 00:42` (format_duration of the elapsed time). The bar reads `● REC 00:42  [ STOP ]`; the dot is drawn.
std::wstring control_bar_label(int64_t elapsed_ms);
std::wstring control_bar_stop_label();  // `[ STOP ]`
// The dot is on for a second, off for a second (never faster than 1 Hz); always on when animations are off.
bool rec_dot_on(int64_t elapsed_ms, bool animate);
// Milliseconds from `elapsed_ms` to the next whole second (1..1000): the bar's only timer.
unsigned ms_to_next_second(int64_t elapsed_ms);
// Length of a constant-frame-rate clip of `frames` frames.
int64_t clip_duration_ms(int64_t frames, int fps);

// The picker was cancelled: ok=0, no path, no warnings (the tray stays silent).
RecordResultMsg cancelled_result();
// Nothing usable was saved: ok=0 and RecorderFailed added to `warnings`, so the tray shows RECORDING FAILED.
RecordResultMsg failed_result(uint32_t warnings, std::wstring_view path);
RecordResultMsg saved_result(std::wstring_view path, uint32_t warnings, int64_t duration_ms, uint64_t bytes,
                             EncodeChoice choice);

}  // namespace javil
