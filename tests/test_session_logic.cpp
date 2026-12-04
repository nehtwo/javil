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
TEST(rec_dot_blinks_at_1_hz) {  // on 500 ms, off 500 ms: one blink a second, never faster
  CHECK(rec_dot_on(0, true));
  CHECK(rec_dot_on(499, true));
  CHECK(!rec_dot_on(500, true));
  CHECK(!rec_dot_on(999, true));
  CHECK(rec_dot_on(1000, true));
  CHECK(!rec_dot_on(1500, true));
  CHECK(rec_dot_on(500, false));  // animations off: steady
  CHECK(rec_dot_on(1500, false));
}
TEST(bar_ticks_on_half_seconds_while_blinking) {  // the next redraw: the next 500 ms step, or whole second when steady
  CHECK_EQ(ms_to_next_tick(0, true), 500u);
  CHECK_EQ(ms_to_next_tick(250, true), 250u);
  CHECK_EQ(ms_to_next_tick(500, true), 500u);
  CHECK_EQ(ms_to_next_tick(999, true), 1u);
  CHECK_EQ(ms_to_next_tick(0, false), 1000u);
  CHECK_EQ(ms_to_next_tick(250, false), 750u);
  CHECK_EQ(ms_to_next_tick(1999, false), 1u);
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
TEST(drawing_origin_is_the_target_top_left) {  // content pixel (0,0) on screen
  const RectI none{0, 0, 0, 0};
  CHECK(drawing_origin({CaptureMode::Region, {100, 50, 500, 350}, 0, 0, {}}, none) == (PointI{100, 50}));
  CHECK(drawing_origin({CaptureMode::Desktop, {-1920, 40, 1920, 1080}, 0, 0, {}}, none) == (PointI{-1920, 40}));
  CHECK(drawing_origin({CaptureMode::Screen, {0, -1080, 1920, 0}, 0, 0, {}}, none) == (PointI{0, -1080}));
}
TEST(drawing_origin_follows_the_window_in_window_mode) {  // its frame bounds now, not where it was picked
  const CaptureTarget t{CaptureMode::Window, {10, 20, 410, 320}, 0x1234, 7, {}};
  CHECK(drawing_origin(t, {300, 200, 900, 700}) == (PointI{300, 200}));
  CHECK(drawing_origin(t, {-500, -30, 100, 400}) == (PointI{-500, -30}));
}
TEST(live_toolbar_area_is_the_recorded_part_of_the_monitor) {
  const RectI mon{0, 0, 1920, 1080};
  CHECK(live_toolbar_area({100, 100, 900, 700}, mon) == (RectI{100, 100, 900, 700}));
  CHECK(live_toolbar_area({-1920, 0, 1920, 1080}, mon) == mon);           // spans two monitors: this one's part
  CHECK(live_toolbar_area({1500, 900, 2500, 1300}, mon) == (RectI{1500, 900, 1920, 1080}));
  CHECK(live_toolbar_area({2000, 0, 3000, 500}, mon) == mon);             // all on another monitor: this whole one
}
TEST(toolbar_moves_off_the_rec_bar) {
  const RectI screen{0, 0, 1920, 1080};
  const RectI bar{800, 1000, 1200, 1052};
  // Apart: unchanged.
  CHECK(clear_of({800, 900, 1200, 952}, bar, screen, 8) == (RectI{800, 900, 1200, 952}));
  CHECK(clear_of({800, 900, 1200, 952}, {0, 0, 0, 0}, screen, 8) == (RectI{800, 900, 1200, 952}));
  // Overlapping: above the bar, gap apart.
  CHECK(clear_of({700, 1010, 1100, 1062}, bar, screen, 8) == (RectI{700, 940, 1100, 992}));
  // No room above (the bar at the top): below it.
  const RectI top_bar{800, 4, 1200, 56};
  CHECK(clear_of({700, 20, 1100, 72}, top_bar, screen, 8) == (RectI{700, 64, 1100, 116}));
  // No room either way: unchanged.
  CHECK(clear_of({0, 0, 100, 60}, {0, 0, 100, 60}, {0, 0, 100, 60}, 8) == (RectI{0, 0, 100, 60}));
}
