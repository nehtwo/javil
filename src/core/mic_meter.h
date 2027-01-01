#pragma once
// The microphone test in Settings: its level bar's maths and colours, and what it says when the mic can't be opened.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/theme.h"

namespace javil {

inline constexpr int kMicTestSeconds = 15;  // a test stops by itself after this

// The largest absolute sample.
float peak_of(const float* samples, size_t count);
// Where a peak sits on the bar, 0..1: its level from -60 dBFS (0) to 0 dBFS (1), clamped.
float meter_position(float peak);
// The bar after dt_s seconds: up to `target` at once, otherwise down by 1.5 bar lengths a second, never below it.
float meter_fall(float shown, float target, float dt_s);
// A lit segment's colour by where it sits on the bar: green at the bottom, yellow at 70 %, red at the top.
Rgb meter_colour(float position);

enum class MicTestState { Off, Opening, Running, NoDevice, Blocked, Failed };
// The state for the outcome of opening (or running) the mic: Running on success (hr >= 0).
MicTestState mic_test_state(int32_t hr);
// What replaces the bar when the mic can't be used; empty otherwise.
std::wstring_view mic_test_message(MicTestState s);

// LISTEN, next to NOISE SUPPRESSION: records the microphone for kListenMs, then plays it as it was and filtered.
inline constexpr int kListenMs = 5000;
enum class ListenState { Off, Opening, Speak, Working, Before, After, NoFilter };
// The microphone or the playback is in use, so the button reads STOP.
bool listen_busy(ListenState s);
// What stands before the level bar. `ms_left`: of the recording.
std::wstring listen_status(ListenState s, int ms_left);

// The line under AUDIO: what LISTEN is doing, or MIC LEVEL, before the bar; or, without a bar, why the mic can't be used.
struct MicLine {
  std::wstring text;
  bool bar = true;
};
MicLine mic_line(MicTestState test, ListenState listen, int ms_left);

}  // namespace javil
