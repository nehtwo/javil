#include "check.h"
#include "core/format.h"
#include "core/session_logic.h"

using namespace javil;

TEST(control_bar_label_text) {
  CHECK_EQ(control_bar_label(0), std::wstring(L"REC 00:00"));
  CHECK_EQ(control_bar_label(42'999), std::wstring(L"REC 00:42"));
  CHECK_EQ(control_bar_label(3'723'000), std::wstring(L"REC 1:02:03"));
  CHECK_EQ(control_bar_stop_label(), std::wstring(L"[ STOP ]"));
}
TEST(rec_dot_blinks_once_a_second) {  // on for a second, off for a second: never faster than 1 Hz
  CHECK(rec_dot_on(0, true));
  CHECK(rec_dot_on(999, true));
  CHECK(!rec_dot_on(1000, true));
  CHECK(rec_dot_on(2000, true));
  CHECK(rec_dot_on(1000, false));  // animations off: steady
}
TEST(ms_to_next_second_tick) {
  CHECK_EQ(ms_to_next_second(0), 1000u);
  CHECK_EQ(ms_to_next_second(250), 750u);
  CHECK_EQ(ms_to_next_second(1999), 1u);
}
TEST(clip_duration_from_frames) {
  CHECK_EQ(clip_duration_ms(0, 60), int64_t(0));
  CHECK_EQ(clip_duration_ms(150, 60), int64_t(2500));
  CHECK_EQ(clip_duration_ms(10, 0), int64_t(0));
}
TEST(recorder_result_cancel_is_silent) {  // Esc: ok=0, no path, no warnings
  const RecordResultMsg r = cancelled_result();
  CHECK_EQ(r.ok, 0u);
  CHECK_EQ(r.warnings, 0u);
  CHECK_EQ(r.path[0], L'\0');
}
TEST(recorder_result_failure_always_has_a_warning) {  // so the tray shows RECORDING FAILED, never nothing
  const RecordResultMsg a = failed_result(0, L"");
  CHECK_EQ(a.ok, 0u);
  CHECK(a.warnings & RecorderFailed);
  const RecordResultMsg b = failed_result(SaveDirFallback, L"C:\\v\\x.mp4");
  CHECK_EQ(b.warnings, uint32_t(SaveDirFallback | RecorderFailed));
  CHECK_EQ(std::wstring(b.path), std::wstring(L"C:\\v\\x.mp4"));
}
TEST(recorder_result_saved) {
  EncodeChoice c{{1280, 720}, 30};
  const RecordResultMsg r = saved_result(L"C:\\v\\x.mp4", StepDown, 2500, 1234, c);
  CHECK_EQ(r.ok, 1u);
  CHECK_EQ(r.warnings, uint32_t(StepDown));
  CHECK_EQ(r.duration_ms, int64_t(2500));
  CHECK_EQ(r.bytes, uint64_t(1234));
  CHECK(r.out_w == 1280 && r.out_h == 720 && r.fps == 30);
  CHECK_EQ(std::wstring(r.path), std::wstring(L"C:\\v\\x.mp4"));
}
TEST(recorder_failed_bit_is_not_a_saved_warning_line) {  // never printed in a CLIP SAVED body
  SavedInfo i{L"C:\\v\\x.mp4", 1000, 1024, RecorderFailed, 1280, 720, 30};
  CHECK(saved_body(i).find(L'\n') == std::wstring::npos);
}
