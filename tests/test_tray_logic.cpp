#include <cwchar>

#include "check.h"
#include "core/tray_logic.h"

using namespace javil;

namespace {

template <class T>
bool has(const std::vector<TrayAction>& actions, const T& x) {
  for (const auto& a : actions) {
    if (const T* p = std::get_if<T>(&a); p && *p == x) return true;
  }
  return false;
}

template <class T>
int count_of(const std::vector<TrayAction>& actions) {
  int n = 0;
  for (const auto& a : actions) n += std::holds_alternative<T>(a) ? 1 : 0;
  return n;
}

}  // namespace

TEST(tray_gif_spawns_its_own_process) {
  TrayController c;
  CHECK(c.on(CaptureHotkey{HotkeyAction::Gif}) == std::vector<TrayAction>{SpawnGif{}});
  // A GIF is independent of a video recording, and pressing the key again goes to the GIF process (it stops).
  c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(c.on(MenuCapture{HotkeyAction::Gif}) == std::vector<TrayAction>{SpawnGif{}});
}

TEST(tray_double_hotkey_spawns_once) {
  TrayController c;
  auto a = c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(a, SpawnRecorder{"region"}) && has(a, RegisterStop{}));
  CHECK(c.on(CaptureHotkey{HotkeyAction::Region}).empty());
  CHECK(c.on(CaptureHotkey{HotkeyAction::Window}).empty());
  CHECK(c.on(MenuCapture{HotkeyAction::FullScreen}).empty());
}
TEST(tray_stop_paths) {
  TrayController c; CHECK(c.on(StopHotkey{}).empty());        // nothing running
  c.on(CaptureHotkey{HotkeyAction::Region}); c.on(RecorderHello{});
  CHECK(has(c.on(TrayLeftClick{}), SendStop{}));              // cancels picker or stops
  CHECK(has(c.on(RecordingStarted{}), IconRecording{})); CHECK(c.recording());
  CHECK(has(c.on(StopHotkey{}), SendStop{}));
}
TEST(tray_draw_hotkey_forwards_only_while_recording) {
  TrayController c;
  CHECK(c.on(DrawHotkey{}).empty());  // nothing running
  c.on(CaptureHotkey{HotkeyAction::Region}); c.on(RecorderHello{});
  CHECK(c.on(DrawHotkey{}) == std::vector<TrayAction>{SendDraw{}});
  c.on(RecorderExited{});
  CHECK(c.on(DrawHotkey{}).empty());
}
TEST(tray_result_then_exit_notifies_once) {
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Region}); c.on(RecorderHello{}); c.on(RecordingStarted{});
  RecordResultMsg r{}; r.ok = 1; wcscpy_s(r.path, L"C:\\v\\a.mp4");
  CHECK(c.on(RecorderResult{r}).empty());
  auto a = c.on(RecorderExited{});
  CHECK(count_of<NotifySaved>(a) == 1 && has(a, UnregisterStop{}) && has(a, IconIdle{}) && count_of<NotifyFailed>(a) == 0);
  CHECK(!c.recorder_running());
}
TEST(tray_cancelled_picker_is_silent) {   // ok=0, no warnings, no path: user pressed Esc
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Region}); RecordResultMsg r{};
  c.on(RecorderResult{r}); auto a = c.on(RecorderExited{});
  CHECK(count_of<NotifySaved>(a) == 0 && count_of<NotifyFailed>(a) == 0 && has(a, UnregisterStop{}));
}
TEST(tray_crash_notifies_failed) {
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Region}); c.on(RecordingStarted{});
  auto a = c.on(RecorderExited{}); CHECK(count_of<NotifyFailed>(a) == 1 && has(a, IconIdle{}));
}
TEST(tray_settings_single) {
  TrayController c; CHECK(has(c.on(MenuSettings{}), SpawnSettings{false}));
  CHECK(has(c.on(OpenSettingsRequest{}), FocusSettings{}));
  c.on(SettingsExited{}); CHECK(has(c.on(MenuSettings{}), SpawnSettings{}));
}
TEST(tray_failed_result_notifies_failed) {   // ok=0 with a path or warnings is a failure, not a cancel
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Window}); c.on(RecordingStarted{});
  RecordResultMsg r{}; r.warnings = DiskFull;
  c.on(RecorderResult{r}); auto a = c.on(RecorderExited{});
  CHECK(count_of<NotifyFailed>(a) == 1 && count_of<NotifySaved>(a) == 0);
  TrayController d; d.on(CaptureHotkey{HotkeyAction::Window});
  RecordResultMsg p{}; wcscpy_s(p.path, L"C:\\v\\b.mp4");
  d.on(RecorderResult{p}); CHECK(count_of<NotifyFailed>(d.on(RecorderExited{})) == 1);
}
TEST(tray_recorder_failed_without_path_notifies_failed) {  // picker or start failure: no file, RecorderFailed
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Region});
  RecordResultMsg r{}; r.warnings = RecorderFailed;
  c.on(RecorderResult{r}); auto a = c.on(RecorderExited{});
  CHECK(count_of<NotifyFailed>(a) == 1 && count_of<NotifySaved>(a) == 0 && has(a, UnregisterStop{}));
}
TEST(tray_stop_before_hello_is_sent_on_hello) {
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(!has(c.on(StopHotkey{}), SendStop{}));
  CHECK(has(c.on(RecorderHello{}), SendStop{}));
}
TEST(tray_left_click_idle_records_region) {
  TrayController c; auto a = c.on(TrayLeftClick{});
  CHECK(has(a, SpawnRecorder{"region"}) && has(a, RegisterStop{}) && c.recorder_running());
}
TEST(tray_modes_and_restart) {
  CHECK(recorder_mode(HotkeyAction::Region) == "region");
  CHECK(recorder_mode(HotkeyAction::DesktopRegion) == "desktop");
  CHECK(recorder_mode(HotkeyAction::Window) == "window");
  CHECK(recorder_mode(HotkeyAction::FullScreen) == "screen");
  TrayController c; c.on(MenuCapture{HotkeyAction::DesktopRegion}); c.on(RecorderExited{});
  CHECK(!c.recorder_running() && !c.recording());
  CHECK(has(c.on(MenuCapture{HotkeyAction::FullScreen}), SpawnRecorder{"screen"}));
}
TEST(tray_saved_info_from_result) {
  RecordResultMsg r{}; r.ok = 1; r.warnings = Hdr; r.duration_ms = 42000; r.bytes = 1234; r.out_w = 1920;
  r.out_h = 1080; r.fps = 60; wcscpy_s(r.path, L"C:\\v\\a.mp4");
  SavedInfo s = to_saved_info(r);
  CHECK(s.path == L"C:\\v\\a.mp4" && s.duration_ms == 42000 && s.bytes == 1234u && s.warnings == (uint32_t)Hdr);
  CHECK(s.out_w == 1920 && s.out_h == 1080 && s.fps == 60);
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Region}); c.on(RecorderResult{r});
  CHECK(has(c.on(RecorderExited{}), NotifySaved{s}));
}
TEST(tray_failed_notice_carries_the_warnings) {  // the balloon names the cause the recorder reported
  TrayController c; c.on(CaptureHotkey{HotkeyAction::Window});
  RecordResultMsg r{}; r.warnings = RecorderFailed | GpuFailed;
  c.on(RecorderResult{r});
  CHECK(has(c.on(RecorderExited{}), NotifyFailed{RecorderFailed | GpuFailed}));
  TrayController d; d.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(d.on(RecorderExited{}), NotifyFailed{0}));  // exited without a result: a crash
}
TEST(tray_result_path_rules) {
  CHECK(result_path_ok(L""));  // a cancel or a failure before any file
  CHECK(result_path_ok(L"C:\\v\\javil_2026-11-30_14-03-22.mp4"));
  CHECK(result_path_ok(L"C:\\v\\A.MP4"));
  CHECK(!result_path_ok(L"C:\\v\\a.exe"));
  CHECK(!result_path_ok(L"C:\\v\\a.mp4.lnk"));
  CHECK(!result_path_ok(L"C:\\v\" /e,calc \"a.mp4"));
  CHECK(!result_path_ok(L".mp4x"));
}
TEST(tray_first_run_notice) {
  CHECK(first_run_title() == L"JAVIL IS RUNNING");
  CHECK(first_run_body(Hotkey{MOD_ALT | MOD_SHIFT, 'R'}) ==
        L"It lives in the hidden icons area. Alt+Shift+R records a region.");
  CHECK(first_run_body(Hotkey{MOD_CONTROL | MOD_WIN, VK_SNAPSHOT}) ==
        L"It lives in the hidden icons area. Ctrl+Win+PrintScreen records a region.");
  CHECK(first_run_body(Hotkey{}) == L"It lives in the hidden icons area.");  // Region unbound
}

TEST(tray_startup_intro_spawns_settings_with_the_intro_once) {
  TrayController c;
  CHECK(has(c.on(StartupIntro{}), SpawnSettings{true}));
  CHECK(c.on(StartupIntro{}).empty());  // already running: nothing more
  CHECK(has(c.on(MenuSettings{}), FocusSettings{}));
  c.on(SettingsExited{});
  CHECK(has(c.on(MenuSettings{}), SpawnSettings{false}));  // the menu never replays the intro
}

TEST(tray_save_replay_key_does_nothing_yet) {
  TrayController c;
  CHECK(c.on(CaptureHotkey{HotkeyAction::SaveReplay}).empty());
  CHECK(recorder_mode(HotkeyAction::SaveReplay).empty());
  // No recorder was spawned, so a real capture key still works.
  CHECK(!c.on(CaptureHotkey{HotkeyAction::Region}).empty());
}
