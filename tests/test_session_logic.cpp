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
TEST(control_bar_draw_label_text) { CHECK_EQ(control_bar_draw_label(), std::wstring(L"[ DRAW ]")); }
TEST(control_bar_draw_part_keeps_stop_in_place) {  // the bar's text between `REC 00:42  ` and `[ STOP ]`
  CHECK_EQ(control_bar_draw_part(false, false), std::wstring());
  CHECK_EQ(control_bar_draw_part(true, false), std::wstring(L"[ DRAW ]  "));
  // Withdrawn mid-recording: blanks as wide as `[ DRAW ]  `, so `[ STOP ]` never moves under the cursor.
  CHECK_EQ(control_bar_draw_part(false, true), std::wstring(10, L' '));
  CHECK_EQ(control_bar_draw_part(false, true).size(), control_bar_draw_part(true, false).size());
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
TEST(drawing_origin_follows_the_window_in_window_mode) {  // its client area now, not where it was picked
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
TEST(keyboard_after_drawing_never_stays_on_the_overlay) {
  // javil's overlay or toolbar has the keyboard: back to the window that had it, else on to another one.
  CHECK(keyboard_after_drawing(true, true) == KeyboardTo::Before);
  CHECK(keyboard_after_drawing(true, false) == KeyboardTo::Next);
  // The user moved on to another window meanwhile: left there.
  CHECK(keyboard_after_drawing(false, true) == KeyboardTo::Stay);
  CHECK(keyboard_after_drawing(false, false) == KeyboardTo::Stay);
}

TEST(failure_detail_for_the_log) {
  CHECK(failure_detail(0, 0) == L"warnings=0x0");
  CHECK(failure_detail(long(0x887A0004), GpuFailed | RecorderFailed) ==
        L"hr=0x887A0004, warnings=0x1200: " + std::wstring(failed_body(GpuFailed)));
  CHECK(failure_detail(0, DiskFull | WriteFailed).find(L"; ") != std::wstring::npos);
}

TEST(control_bar_marked_keeps_its_width) {
  CHECK(control_bar_marked(control_bar_label(42'000)) == L"MARKED   ");
  CHECK_EQ(control_bar_marked(control_bar_label(4'000'000)).size(), control_bar_label(4'000'000).size());
}
