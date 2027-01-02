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
TEST(tray_mark_goes_to_the_recording_or_the_replay) {
  TrayController c;
  CHECK(c.on(MarkHotkey{}).empty());  // nothing running
  c.on(CaptureHotkey{HotkeyAction::Region}); c.on(RecorderHello{});
  CHECK(c.on(MarkHotkey{}).empty());  // still choosing the area
  c.on(RecordingStarted{});
  CHECK(c.on(MarkHotkey{}) == std::vector<TrayAction>{SendMark{false}});
  c.on(RecorderExited{});
  CHECK(c.on(MarkHotkey{}).empty());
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

TEST(tracks_notice_copy) {
  CHECK(tracks_notice_title() == L"GAME REPLAYS NOW SAVE DISCORD AND BROWSER SOUND");
  CHECK(tracks_notice_body() ==
        L"Each is its own track. Turn off SEPARATE TRACKS in Settings to save only the game and your mic.");
  CHECK(tracks_notice_title().size() <= 63);  // NOTIFYICONDATA's limits
  CHECK(tracks_notice_body().size() <= 255);
}
TEST(tracks_notice_steps) {
  // waits, replay, SEPARATE TRACKS, icon
  CHECK(tracks_notice_step(true, true, true, true) == TracksNotice::Show);
  CHECK(tracks_notice_step(true, false, true, true) == TracksNotice::Wait);   // until instant replay is on
  CHECK(tracks_notice_step(true, true, true, false) == TracksNotice::Wait);   // until the icon is there
  CHECK(tracks_notice_step(true, true, false, true) == TracksNotice::Drop);   // turned off already: not true any more
  CHECK(tracks_notice_step(true, false, false, false) == TracksNotice::Drop);
  CHECK(tracks_notice_step(false, true, true, true) == TracksNotice::Wait);   // nothing to tell
  CHECK(tracks_notice_step(false, true, false, true) == TracksNotice::Wait);
}

TEST(tray_startup_intro_spawns_settings_with_the_intro_once) {
  TrayController c;
  CHECK(has(c.on(StartupIntro{}), SpawnSettings{true}));
  CHECK(c.on(StartupIntro{}).empty());  // already running: nothing more
  CHECK(has(c.on(MenuSettings{}), FocusSettings{}));
  c.on(SettingsExited{});
  CHECK(has(c.on(MenuSettings{}), SpawnSettings{false}));  // the menu never replays the intro
}

TEST(tray_save_replay_key_routes_to_the_replay) {
  TrayController c;
  CHECK(c.on(CaptureHotkey{HotkeyAction::SaveReplay}) == std::vector<TrayAction>{NotifyNoReplay{}});
  CHECK(recorder_mode(HotkeyAction::SaveReplay).empty());
  // No recorder was spawned, so a real capture key still works.
  CHECK(!c.on(CaptureHotkey{HotkeyAction::Region}).empty());
  TrayController r;
  r.on(ReplaySettingChanged{true}); r.on(GameFront{100, L"Game"}); r.on(ReplayState{kReplayRunning});
  CHECK(r.on(CaptureHotkey{HotkeyAction::SaveReplay}) == std::vector<TrayAction>{SendSaveReplay{}, StartReplaySaveTimer{}});
}
// ---- instant replay ----

namespace {

const std::wstring kDash = L"\u2014";

TrayController replay_ready() {  // replay on, a game in front, its process spawned
  TrayController c;
  c.on(ReplaySettingChanged{true});
  c.on(GameFront{100, L"Game"});
  return c;
}
TrayController replay_running() {  // ... and sending Running
  TrayController c = replay_ready();
  c.on(ReplayHello{});
  c.on(ReplayState{kReplayRunning});
  return c;
}
RecordResultMsg saved_ok() {
  RecordResultMsg r{}; r.ok = 1; r.duration_ms = 600000; r.bytes = 5000; wcscpy_s(r.path, L"C:\\v\\r.mp4");
  return r;
}

}  // namespace

TEST(tray_game_front_starts_replay) {
  TrayController c; c.on(ReplaySettingChanged{true});
  CHECK(c.on(GameFront{100, L"Game"}) == std::vector<TrayAction>{FinishSessions{}, SpawnReplay{100}});
  CHECK(c.on(ReplayHello{}).empty());  // Hello only marks it connected
  auto a = c.on(ReplayState{kReplayRunning});
  CHECK(c.on(MarkHotkey{}) == std::vector<TrayAction>{SendMark{true}});
  CHECK(a == std::vector<TrayAction>{SetTooltip{L"REPLAY ON " + kDash + L" Game"}});
}
TEST(tray_game_front_ignored_while_one_runs) {
  auto c = replay_running();
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  CHECK(c.on(GameFront{200, L"Other"}).empty());
}
TEST(tray_game_front_ignored_when_off) {
  TrayController c;
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  c.on(ReplaySettingChanged{true}); c.on(ReplaySettingChanged{false});
  CHECK(c.on(GameFront{100, L"Game"}).empty());
}
TEST(tray_capture_pauses_replay_first) {
  auto c = replay_running();
  auto a = c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(a, SendReplayStop{}) && has(a, StartReplayStopTimer{}) && !has(a, SpawnRecorder{"region"}));
  CHECK(!c.recorder_running());
  CHECK(c.on(CaptureHotkey{HotkeyAction::Window}).empty());  // one pause at a time
  auto b = c.on(ReplayExited{});
  CHECK(has(b, SpawnRecorder{"region"}) && has(b, RegisterStop{}) && c.recorder_running());
}
TEST(tray_menu_capture_pauses_replay_too) {
  auto c = replay_running();
  CHECK(has(c.on(MenuCapture{HotkeyAction::FullScreen}), SendReplayStop{}));
  CHECK(has(c.on(ReplayState{kReplayReleased}), SpawnRecorder{"screen"}));
}
TEST(tray_replay_stop_timeout_kills) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region});
  auto a = c.on(ReplayStopTimeout{});
  CHECK(a.size() >= 2 && std::holds_alternative<KillReplay>(a[0]) && has(a, SpawnRecorder{"region"}));
  CHECK(count_of<SpawnRecorder>(c.on(ReplayExited{})) == 0);  // the recorder spawned once only
  CHECK(c.on(ReplayStopTimeout{}).empty());  // stale
}
TEST(tray_replay_spawns_recorder_once_on_released) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(c.on(ReplayState{kReplayReleased}), SpawnRecorder{"region"}));
  CHECK(c.on(ReplayExited{}) == std::vector<TrayAction>{FinishSessions{}});
  CHECK(c.on(ReplayStopTimeout{}).empty());
}
TEST(tray_gif_pauses_replay) {
  auto c = replay_running();
  auto a = c.on(CaptureHotkey{HotkeyAction::Gif});
  CHECK(has(a, SendReplayStop{}) && has(a, StartReplayStopTimer{}) && !has(a, SpawnGif{}));
  CHECK(has(c.on(ReplayExited{}), SpawnGif{}));
  CHECK(c.on(GameFront{100, L"Game"}).empty());  // no replay while the GIF runs
}
TEST(tray_replay_resumes_after_recording) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region}); c.on(ReplayExited{});
  c.on(GameFront{100, L"Game"});  // the poll carries on, nothing spawns meanwhile
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  auto a = c.on(RecorderExited{});
  CHECK(has(a, SpawnReplay{100}));
}
TEST(tray_replay_resumes_after_gif) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Gif}); c.on(ReplayExited{});
  CHECK(c.on(GifExited{}) == std::vector<TrayAction>{FinishSessions{}, SpawnReplay{100}});
}
TEST(tray_no_resume_when_game_gone) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region}); c.on(ReplayExited{});
  c.on(GameExited{});
  CHECK(!has(c.on(RecorderExited{}), SpawnReplay{100}));
  TrayController d;  // replay off
  d.on(GameFront{100, L"Game"}); d.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(!has(d.on(RecorderExited{}), SpawnReplay{100}));
}
TEST(tray_save_replay_sends) {
  auto c = replay_running();
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{SendSaveReplay{}, StartReplaySaveTimer{}});
  CHECK(c.on(SaveReplayHotkey{}).empty());  // a save is in flight: ignored
  c.on(ReplaySaved{saved_ok()});
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{SendSaveReplay{}, StartReplaySaveTimer{}});
}
TEST(tray_save_replay_none_running) {
  TrayController c;
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{NotifyNoReplay{}});
}
TEST(tray_save_replay_before_running) {
  auto c = replay_ready();
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{NotifyNoReplay{}});
  c.on(ReplayHello{});
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{NotifyNoReplay{}});
  c.on(ReplayState{kReplayRunning});
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{SendSaveReplay{}, StartReplaySaveTimer{}});
}
TEST(tray_save_replay_while_paused) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{NotifyNoReplay{}});
  c.on(ReplayExited{});
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{NotifyNoReplay{}});
}
TEST(tray_replay_stop_waits_for_save) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{});
  auto a = c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(a == std::vector<TrayAction>{SendReplayStop{}});  // no timer while the save runs
  auto b = c.on(ReplayState{kReplayReleased});
  CHECK(has(b, SpawnRecorder{"region"}));
  auto n = c.on(ReplaySaved{saved_ok()});
  CHECK(count_of<NotifyReplaySaved>(n) == 1 && count_of<SpawnRecorder>(n) == 0);
  CHECK(has(n, StartReplayStopTimer{}));  // the child still has to exit
  CHECK(c.on(ReplayExited{}) == std::vector<TrayAction>{FinishSessions{}});
}
TEST(tray_replay_stop_timer_starts_at_saved) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{}); c.on(CaptureHotkey{HotkeyAction::Region});
  auto n = c.on(ReplaySaved{saved_ok()});
  CHECK(has(n, StartReplayStopTimer{}));
}
TEST(tray_replay_exit_ends_the_save_wait) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{}); c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(c.on(ReplayExited{}), SpawnRecorder{"region"}));
}
TEST(tray_replay_saved_notifies) {
  auto c = replay_running(); c.on(SaveReplayHotkey{});
  RecordResultMsg r = saved_ok();
  CHECK(c.on(ReplaySaved{r}) == std::vector<TrayAction>{NotifyReplaySaved{to_saved_info(r)}});
  RecordResultMsg none{}; none.warnings = RecorderFailed | NothingBuffered;
  c.on(SaveReplayHotkey{});
  CHECK(c.on(ReplaySaved{none}) == std::vector<TrayAction>{NotifyNoReplay{true}});
  RecordResultMsg full{}; full.warnings = RecorderFailed | DiskFull;
  c.on(SaveReplayHotkey{});
  CHECK(c.on(ReplaySaved{full}) == std::vector<TrayAction>{NotifyReplayFailed{RecorderFailed | DiskFull}});
}
TEST(tray_replay_state_tooltips) {
  struct Case { uint32_t state; std::wstring text; };
  const Case cases[] = {{kReplayNoGpu, L"REPLAY OFF " + kDash + L" NO GPU ENCODER"},
                        {kReplayDiskFull, L"REPLAY OFF " + kDash + L" DISK FULL"},
                        {kReplayCantCapture, L"REPLAY CAN'T CAPTURE Game"},
                        {kReplayFailed, L"REPLAY OFF"}};
  for (const auto& k : cases) {
    auto c = replay_ready(); c.on(ReplayHello{});
    CHECK(c.on(ReplayState{k.state}) == std::vector<TrayAction>{SetTooltip{k.text}});
    CHECK(!has(c.on(ReplayExited{}), SetTooltip{idle_tooltip()}));  // the failure stays on show
  }
}
TEST(tray_unexpected_exit_counts_as_failed) {
  auto c = replay_running();
  auto a = c.on(ReplayExited{});
  CHECK(has(a, SetTooltip{L"REPLAY OFF"}) && has(a, SpawnReplay{100}));  // one respawn
  c.on(ReplayHello{});
  CHECK(has(c.on(ReplayExited{}), SetTooltip{L"REPLAY OFF"}));
  CHECK(c.on(GameFront{100, L"Game"}).empty());                 // not a second
  c.on(GameExited{});
  CHECK(has(c.on(GameFront{100, L"Game"}), SpawnReplay{100}));  // a new game process
}
TEST(tray_failed_respawns_once_per_focus) {
  auto c = replay_running();
  c.on(ReplayExited{}); c.on(ReplayExited{});  // failed twice in this focus
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  c.on(GameLeftFront{});
  CHECK(has(c.on(GameFront{100, L"Game"}), SpawnReplay{100}));  // back in front: a new focus
}TEST(tray_cant_capture_waits_for_the_game_to_return) {
  auto c = replay_ready(); c.on(ReplayState{kReplayCantCapture}); c.on(ReplayExited{});
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  c.on(GameLeftFront{});
  CHECK(has(c.on(GameFront{100, L"Game"}), SpawnReplay{100}));  // left the front and came back
}TEST(tray_cant_capture_respawns_after_the_game_exits) {
  auto d = replay_ready(); d.on(ReplayState{kReplayCantCapture}); d.on(ReplayExited{});
  d.on(GameExited{});
  CHECK(has(d.on(GameFront{100, L"Game"}), SpawnReplay{100}));
}
TEST(tray_other_game_in_front_is_ignored_while_one_is_tracked) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(c.on(GameFront{200, L"Other"}).empty());  // no change of game
  c.on(ReplayExited{});
  CHECK(c.on(GameFront{200, L"Other"}).empty());
  CHECK(has(c.on(RecorderExited{}), SpawnReplay{100}));  // the first game resumes
}TEST(tray_no_gpu_waits_for_a_setting_change) {
  auto c = replay_ready(); c.on(ReplayState{kReplayNoGpu}); c.on(ReplayExited{});
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  c.on(GameExited{});
  CHECK(c.on(GameFront{300, L"Next"}).empty());
  CHECK(has(c.on(ReplaySettingChanged{true}), SpawnReplay{300}));
  auto d = replay_ready(); d.on(ReplayState{kReplayNoGpu}); d.on(ReplayExited{});
  CHECK(has(d.on(ReplaySettingsReloaded{}), SpawnReplay{100}));
}
TEST(tray_disk_full_waits_for_the_next_game) {
  auto c = replay_ready(); c.on(ReplayState{kReplayDiskFull}); c.on(ReplayExited{});
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  c.on(GameLeftFront{});
  CHECK(c.on(GameFront{100, L"Game"}).empty());  // leaving the front does not lift it
  CHECK(c.on(GameFront{200, L"Other"}).empty());  // nor does another game while this one is tracked
  c.on(GameExited{});
  CHECK(has(c.on(GameFront{200, L"Other"}), SpawnReplay{200}));
}TEST(tray_recorder_resume_respects_blocks) {
  auto c = replay_ready(); c.on(ReplayState{kReplayCantCapture}); c.on(ReplayExited{});
  c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(!has(c.on(RecorderExited{}), SpawnReplay{100}));
}
TEST(tray_game_exited_clears_tooltip) {
  auto c = replay_running();
  auto a = c.on(GameExited{});
  CHECK(has(a, SetTooltip{idle_tooltip()}) && has(a, SendReplayStop{}));
  CHECK(c.on(ReplayExited{}) == std::vector<TrayAction>{FinishSessions{}});
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{NotifyNoReplay{}});
  TrayController d;  // no child: only the tooltip
  CHECK(d.on(GameExited{}) == std::vector<TrayAction>{SetTooltip{idle_tooltip()}});
}
TEST(tray_replay_turned_off_stops) {
  auto c = replay_running();
  auto a = c.on(ReplaySettingChanged{false});
  CHECK(has(a, SendReplayStop{}) && has(a, StartReplayStopTimer{}));
  CHECK(has(c.on(ReplayExited{}), SetTooltip{idle_tooltip()}));
  CHECK(c.on(GameFront{100, L"Game"}).empty());  // no respawn
  CHECK(has(c.on(ReplaySettingChanged{true}), SpawnReplay{100}));  // on again, game known
}
TEST(tray_replay_one_child_even_while_stopping) {
  auto c = replay_running();
  c.on(ReplaySettingChanged{false});
  c.on(ReplaySettingChanged{true});  // the old one is still on its way out
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{100}));
}
TEST(tray_replay_reload_restarts) {
  auto c = replay_running();
  CHECK(has(c.on(ReplaySettingsReloaded{}), SendReplayStop{}));
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{100}));
}
TEST(tray_hello_without_child_is_ignored) {
  TrayController c;
  CHECK(c.on(ReplayState{kReplayRunning}).empty());
  CHECK(c.on(ReplayExited{}).empty());
}

TEST(tray_replay_resumes_on_exit_after_a_recording_that_ended_first) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{}); c.on(CaptureHotkey{HotkeyAction::Region});
  c.on(ReplayState{kReplayReleased});  // the recording starts here
  CHECK(count_of<SpawnReplay>(c.on(RecorderExited{})) == 0);  // the child is still up
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{100}));
  CHECK(c.replay_child());
}
TEST(tray_capture_after_release_starts_at_once) {
  auto c = replay_running();
  c.on(ReplaySettingChanged{false});  // stopping
  c.on(ReplayState{kReplayReleased});
  CHECK(has(c.on(CaptureHotkey{HotkeyAction::Region}), SpawnRecorder{"region"}));
  CHECK(c.recorder_running());
  auto d = replay_running();
  d.on(ReplaySettingChanged{false}); d.on(ReplayState{kReplayReleased});
  CHECK(has(d.on(CaptureHotkey{HotkeyAction::Gif}), SpawnGif{}));
}
TEST(tray_stop_during_a_pause_cancels_the_capture) {
  auto c = replay_running();
  c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(c.on(StopHotkey{}).empty());
  auto a = c.on(ReplayExited{});
  CHECK(count_of<SpawnRecorder>(a) == 0 && has(a, SpawnReplay{100}));
  CHECK(!c.recorder_running());
}
TEST(tray_game_left_front_never_stops_the_replay) {
  auto c = replay_running();
  CHECK(c.on(GameLeftFront{}).empty());
  CHECK(c.replay_child());
  CHECK(c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{SendSaveReplay{}, StartReplaySaveTimer{}});
}
TEST(tray_excluded_game_frees_the_slot) {  // the tray feeds GameExited when a reload drops the tracked game
  auto c = replay_running();
  auto out = c.on(GameExited{});
  CHECK(has(out, SendReplayStop{}));
  CHECK(c.on(GameFront{200, L"Other"}).empty());  // the old child is still on its way out
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{200}));
  auto d = replay_running();
  d.on(GameExited{});
  d.on(ReplayExited{});
  CHECK(has(d.on(GameFront{200, L"Other"}), SpawnReplay{200}));
}
TEST(tray_save_timeout_alone_shows_no_failure) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{});
  CHECK(c.on(ReplaySaveTimeout{}).empty());  // a slow save is not a failed one
  CHECK(c.save_in_flight());                 // still running: a second press is not posted to the busy child
  CHECK(c.on(SaveReplayHotkey{}).empty());
  auto out = c.on(ReplaySaved{saved_ok()});  // the late result is the only message
  CHECK(has(out, NotifyReplaySaved{to_saved_info(saved_ok())}));
  CHECK(!has(out, NotifyReplayFailed{RecorderFailed}));
  CHECK(!c.save_in_flight());
  CHECK(c.on(ReplaySaveTimeout{}).empty());  // stale
  CHECK((c.on(SaveReplayHotkey{}) == std::vector<TrayAction>{SendSaveReplay{}, StartReplaySaveTimer{}}));  // a new save
}
TEST(tray_stop_after_a_save_timeout_rearms_the_limit) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{});
  c.on(ReplaySaveTimeout{});
  auto out = c.on(GameExited{});
  CHECK(has(out, SendReplayStop{}));
  CHECK(has(out, StartReplaySaveTimer{}));  // the first limit is spent; the wait stays bounded
  CHECK(!has(out, StartReplayStopTimer{}));
  auto k = c.on(ReplaySaveTimeout{});
  CHECK(has(k, KillReplay{}));
  CHECK(has(k, NotifyReplayFailed{RecorderFailed}));
}
TEST(tray_save_timeout_while_stopping_kills) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{});
  c.on(CaptureHotkey{HotkeyAction::Region});  // Stop, no kill timer while saving
  auto out = c.on(ReplaySaveTimeout{});
  CHECK(has(out, NotifyReplayFailed{RecorderFailed}));
  CHECK(has(out, KillReplay{}));
  CHECK(has(out, SpawnRecorder{"region"}));
  auto e = c.on(ReplayExited{});
  CHECK(!has(e, SpawnRecorder{"region"}) && !has(e, SpawnReplay{100}));  // the recording already started
}
TEST(tray_save_timeout_after_saved_is_stale) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{});
  c.on(ReplaySaved{saved_ok()});
  CHECK(c.on(ReplaySaveTimeout{}).empty());
}
TEST(tray_exit_during_a_save_notifies_failed) {
  auto c = replay_running();
  c.on(SaveReplayHotkey{});
  CHECK(has(c.on(ReplayExited{}), NotifyReplayFailed{RecorderFailed}));
  auto d = replay_running();
  d.on(SaveReplayHotkey{});
  d.on(ReplaySaved{saved_ok()});
  CHECK(!has(d.on(ReplayExited{}), NotifyReplayFailed{RecorderFailed}));
}

TEST(tray_startup_shows_the_intro_only_for_a_manual_start_without_skip_intro) {
  CHECK(startup_shows_intro(false, false));
  CHECK(!startup_shows_intro(true, false));  // started by Windows at sign-in
  CHECK(!startup_shows_intro(false, true));  // SKIP INTRO
  CHECK(!startup_shows_intro(true, true));
}

// DESKTOP replay: no game needed.
static TrayController desktop_running() {
  TrayController c;
  c.on(ReplaySettingChanged{true, ReplayMode::Desktop});
  c.on(ReplayState{kReplayRunning});
  return c;
}
TEST(desktop_replay_starts_without_a_game) {
  TrayController c;
  CHECK(c.on(ReplaySettingChanged{true, ReplayMode::Desktop}) == std::vector<TrayAction>{FinishSessions{}, SpawnReplay{0, ReplayMode::Desktop}});
  CHECK(has(c.on(ReplayState{kReplayRunning}), SetTooltip{L"INSTANT REPLAY: DESKTOP"}));
}
TEST(desktop_replay_comes_back_after_a_recording) {
  auto c = desktop_running();
  auto a = c.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(a, SendReplayStop{}));
  CHECK(has(c.on(ReplayState{kReplayReleased}), SpawnRecorder{"region"}));
  c.on(ReplayExited{});
  CHECK(has(c.on(RecorderExited{}), SpawnReplay{0, ReplayMode::Desktop}));
}
TEST(desktop_replay_ignores_game_events) {
  auto c = desktop_running();
  CHECK(c.on(GameFront{100, L"Game"}).empty());
  CHECK(c.on(GameLeftFront{}).empty());
  CHECK(c.on(GameExited{}).empty());
  CHECK(c.on(GameFront{200, L"Other"}).empty());
  CHECK(!has(c.on(ReplayExited{}), SpawnReplay{200, ReplayMode::Games}));  // a restart is still desktop
}
TEST(switching_to_desktop_restarts_the_child) {
  auto c = replay_running();
  CHECK(has(c.on(ReplaySettingsReloaded{ReplayMode::Desktop}), SendReplayStop{}));
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
}
TEST(switching_back_to_games_restarts_on_the_known_game) {
  auto c = replay_running();
  c.on(ReplaySettingsReloaded{ReplayMode::Desktop}); c.on(ReplayExited{});
  CHECK(has(c.on(ReplaySettingsReloaded{ReplayMode::Games}), SendReplayStop{}));
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{100, ReplayMode::Games}));
}
TEST(desktop_replay_failure_respawns_once) {
  auto c = desktop_running();
  c.on(ReplayState{kReplayFailed}); CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
  c.on(ReplayState{kReplayFailed}); CHECK(!has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
}
TEST(desktop_blocked_by_disk_full_starts_after_a_settings_save) {
  auto c = desktop_running();
  c.on(ReplayState{kReplayDiskFull}); c.on(ReplayExited{});
  CHECK(c.replay_blocked());
  CHECK(has(c.on(ReplaySettingsReloaded{ReplayMode::Desktop}), SpawnReplay{0, ReplayMode::Desktop}));
  CHECK(!c.replay_blocked());
}
TEST(desktop_blocked_by_failures_starts_after_off_and_on) {
  auto c = desktop_running();
  c.on(ReplayState{kReplayFailed}); c.on(ReplayExited{});
  c.on(ReplayState{kReplayFailed}); c.on(ReplayExited{});
  CHECK(c.replay_blocked());
  c.on(ReplaySettingChanged{false, ReplayMode::Desktop});
  CHECK(has(c.on(ReplaySettingChanged{true, ReplayMode::Desktop}), SpawnReplay{0, ReplayMode::Desktop}));
}
TEST(games_blocks_are_not_cleared_by_a_settings_save) {
  auto c = replay_running();
  c.on(ReplayState{kReplayDiskFull}); c.on(ReplayExited{});
  CHECK(!has(c.on(ReplaySettingsReloaded{ReplayMode::Games}), SpawnReplay{100, ReplayMode::Games}));
}
TEST(a_failed_exit_of_the_old_mode_child_does_not_count) {
  auto c = replay_running();
  c.on(ReplaySettingsReloaded{ReplayMode::Desktop});  // stopping the game child
  c.on(ReplayState{kReplayFailed});
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
  c.on(ReplayState{kReplayFailed});
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));  // only one failure counted
}

TEST(desktop_monitor_change_respawns_without_counting_a_failure) {
  auto c = desktop_running();
  for (int i = 0; i < 3; ++i) {
    c.on(ReplayState{kReplayMonitorChanged});
    CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
    CHECK(!c.replay_blocked());
  }
  // failed_count_ is untouched: the first real failure after them still gets its respawn.
  c.on(ReplayState{kReplayFailed}); CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
  c.on(ReplayState{kReplayFailed}); CHECK(!has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
}

// A desktop CantCapture block (no main monitor yet, locked screen) clears on a retry event.
TEST(desktop_cant_capture_block_clears_on_a_retry) {
  auto c = desktop_running();
  c.on(ReplayState{kReplayCantCapture});
  c.on(ReplayExited{});
  CHECK(c.replay_blocked());
  CHECK(c.desktop_cant_blocked());
  CHECK(c.on(DesktopRetry{}) == std::vector<TrayAction>{FinishSessions{}, SpawnReplay{0, ReplayMode::Desktop}});
  CHECK(!c.replay_blocked());
  CHECK(!c.desktop_cant_blocked());
}
TEST(desktop_retry_leaves_the_other_blocks) {
  auto c = desktop_running();
  c.on(ReplayState{kReplayDiskFull}); c.on(ReplayExited{});
  CHECK(!c.desktop_cant_blocked());
  CHECK(c.on(DesktopRetry{}).empty());
  CHECK(c.replay_blocked());
  auto n = desktop_running();
  n.on(ReplayState{kReplayNoGpu}); n.on(ReplayExited{});
  CHECK(n.on(DesktopRetry{}).empty());
  CHECK(n.replay_blocked());
  auto f = desktop_running();
  f.on(ReplayState{kReplayFailed}); f.on(ReplayExited{});
  f.on(ReplayState{kReplayFailed}); f.on(ReplayExited{});
  CHECK(f.on(DesktopRetry{}).empty());
  CHECK(f.replay_blocked());
}
TEST(desktop_retry_does_nothing_in_games_mode_or_when_unblocked) {
  auto c = replay_running();
  c.on(ReplayState{kReplayCantCapture}); c.on(ReplayExited{});
  CHECK(!c.desktop_cant_blocked());
  CHECK(c.on(DesktopRetry{}).empty());
  CHECK(c.replay_blocked());  // GAMES: only a new focus clears it
  auto d = desktop_running();
  CHECK(d.on(DesktopRetry{}).empty());  // running, not blocked
}
TEST(desktop_retry_with_a_recording_waits_for_it) {
  auto c = desktop_running();
  c.on(ReplayState{kReplayCantCapture});
  c.on(ReplayExited{});
  c.on(CaptureHotkey{HotkeyAction::Region});  // child already gone: the recorder starts
  CHECK(c.on(DesktopRetry{}).empty());        // not started while recording; the block is cleared
  CHECK(has(c.on(RecorderExited{}), SpawnReplay{0, ReplayMode::Desktop}));
}

// ---- AUTO replay ----

static TrayController auto_running() {
  TrayController c;
  c.on(ReplaySettingChanged{true, ReplayMode::Auto});
  c.on(ReplayHello{});
  c.on(ReplayState{kReplayRunning});
  return c;
}
TEST(tray_auto_starts_without_a_game) {
  TrayController c;
  CHECK(c.on(ReplaySettingChanged{true, ReplayMode::Auto}) == std::vector<TrayAction>{FinishSessions{}, SpawnReplay{0, ReplayMode::Auto}});
  CHECK(has(c.on(ReplayState{kReplayRunning}), SetTooltip{L"INSTANT REPLAY: AUTO (DESKTOP)"}));
}
TEST(tray_auto_game_front_targets_the_child) {
  auto c = auto_running();
  CHECK(c.on(GameFront{7, L"Game"}) == std::vector<TrayAction>{SendReplayTarget{7}});
  CHECK(c.on(GameFront{7, L"Game"}).empty());
  CHECK(c.on(GameLeftFront{}) == std::vector<TrayAction>{SendReplayTarget{0}});
  CHECK(c.on(GameExited{}).empty());
  CHECK(c.on(GameFront{7, L"Game"}) == std::vector<TrayAction>{SendReplayTarget{7}});  // back in front
  CHECK(c.on(GameExited{}) == std::vector<TrayAction>{SendReplayTarget{0}});
}
TEST(tray_auto_never_restarts_on_game_events) {
  auto c = auto_running();
  std::vector<TrayAction> all;
  for (const TrayEvent& e : std::vector<TrayEvent>{GameFront{7, L"Game"}, GameFront{8, L"Other"}, GameLeftFront{},
                                                  GameFront{7, L"Game"}, GameExited{}, GameFront{9, L"Third"}}) {
    for (auto& a : c.on(e)) all.push_back(a);
  }
  for (const TrayAction& a : all) CHECK(std::holds_alternative<SendReplayTarget>(a));
  CHECK(!c.replay_blocked());
}
TEST(tray_auto_resends_after_pause) {
  auto c = auto_running();
  c.on(GameFront{7, L"Game"});
  CHECK(has(c.on(CaptureHotkey{HotkeyAction::Region}), SendReplayStop{}));
  CHECK(has(c.on(ReplayState{kReplayReleased}), SpawnRecorder{"region"}));
  c.on(ReplayExited{});
  CHECK(has(c.on(RecorderExited{}), SpawnReplay{0, ReplayMode::Auto}));
  c.on(ReplayHello{});
  CHECK(has(c.on(ReplayState{kReplayRunning}), SendReplayTarget{7}));
}
TEST(tray_auto_does_not_resend_a_game_that_left_the_front) {
  auto c = auto_running();
  c.on(GameFront{7, L"Game"});
  c.on(GameLeftFront{});
  c.on(CaptureHotkey{HotkeyAction::Region});
  c.on(ReplayState{kReplayReleased});
  c.on(ReplayExited{});
  c.on(RecorderExited{});
  CHECK(!has(c.on(ReplayState{kReplayRunning}), SendReplayTarget{7}));
}
TEST(tray_auto_phase_tooltip) {
  auto c = auto_running();
  CHECK(c.on(ReplayState{kReplayAutoGame}) == std::vector<TrayAction>{SetTooltip{L"INSTANT REPLAY: AUTO (GAME)"}});
  CHECK(c.on(ReplayState{kReplayAutoDesktop}) == std::vector<TrayAction>{SetTooltip{L"INSTANT REPLAY: AUTO (DESKTOP)"}});
  CHECK(!c.replay_blocked());
  CHECK(has(c.on(SaveReplayHotkey{}), SendSaveReplay{}));  // still running: the phase is no Released
  // Only an AUTO child takes the phase.
  auto d = desktop_running();
  CHECK(d.on(ReplayState{kReplayAutoGame}).empty());
  auto g = replay_running();
  CHECK(g.on(ReplayState{kReplayAutoDesktop}).empty());
}
TEST(tray_mode_change_restarts_auto) {
  auto c = auto_running();
  CHECK(has(c.on(ReplaySettingsReloaded{ReplayMode::Games}), SendReplayStop{}));
  c.on(ReplayState{kReplayReleased});
  CHECK(!has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Games}));  // GAMES waits for a game
  CHECK(has(c.on(GameFront{100, L"Game"}), SpawnReplay{100, ReplayMode::Games}));
  // And back: a GAMES child gives way to AUTO.
  CHECK(has(c.on(ReplaySettingsReloaded{ReplayMode::Auto}), SendReplayStop{}));
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Auto}));
  // AUTO <-> DESKTOP likewise.
  c.on(ReplayState{kReplayRunning});
  CHECK(has(c.on(ReplaySettingChanged{true, ReplayMode::Desktop}), SendReplayStop{}));
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Desktop}));
  CHECK(has(c.on(ReplaySettingsReloaded{ReplayMode::Auto}), SendReplayStop{}));
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Auto}));
}
TEST(tray_auto_cant_block_retries) {
  auto c = auto_running();
  c.on(ReplayState{kReplayCantCapture});
  c.on(ReplayExited{});
  CHECK(c.replay_blocked());
  CHECK(c.desktop_cant_blocked());
  CHECK(c.on(DesktopRetry{}) == std::vector<TrayAction>{FinishSessions{}, SpawnReplay{0, ReplayMode::Auto}});
  CHECK(!c.desktop_cant_blocked());
}
TEST(tray_auto_monitor_change_and_failure_respawn_like_desktop) {
  auto c = auto_running();
  c.on(ReplayState{kReplayMonitorChanged});
  CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Auto}));
  c.on(ReplayState{kReplayFailed}); CHECK(has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Auto}));
  c.on(ReplayState{kReplayFailed}); CHECK(!has(c.on(ReplayExited{}), SpawnReplay{0, ReplayMode::Auto}));
}

// --- Whole sessions ---

TEST(tray_finishing_replay_is_out_of_the_way) {
  auto c = replay_running();
  c.on(ReplaySettingsReloaded{});
  c.on(ReplayState{kReplayReleased});
  auto a = c.on(ReplayState{kReplayFinishing});
  CHECK(count_of<SpawnReplay>(a) == 1 && count_of<FinishSessions>(a) == 1);  // the next one starts at once
  CHECK(!has(c.on(ReplayStopTimeout{}), KillReplay{}));                     // and nothing of the old one's hits it
  auto d = replay_running();
  d.on(ReplaySettingChanged{false});
  CHECK(!has(d.on(ReplayState{kReplayFinishing}), FinishSessions{}));  // it is at it itself
  CHECK(!d.replay_child());  // so Quit does not wait for it, or end it
  CHECK(d.on(ReplayStopTimeout{}).empty() && d.on(ReplayExited{}).empty());
  auto e = replay_running();
  e.on(CaptureHotkey{HotkeyAction::Region});
  CHECK(has(e.on(ReplayState{kReplayFinishing}), SpawnRecorder{"region"}));  // also without kReplayReleased
}
TEST(tray_failure_then_finishing_counts_once) {
  auto c = replay_ready();
  c.on(ReplayState{kReplayFailed});
  CHECK(has(c.on(ReplayState{kReplayFinishing}), SpawnReplay{100}));
  c.on(ReplayState{kReplayFailed});
  CHECK(count_of<SpawnReplay>(c.on(ReplayState{kReplayFinishing})) == 0);
  auto d = replay_ready();
  d.on(ReplayState{kReplayNoGpu});
  CHECK(d.on(ReplayState{kReplayFinishing}).empty());
  CHECK(d.replay_nogpu_blocked());
}
TEST(tray_finishes_sessions_after_a_crash_and_at_every_start) {
  TrayController off;
  CHECK(off.on(ReplaySettingChanged{false}) == std::vector<TrayAction>{FinishSessions{}});  // the tray's start
  CHECK(off.on(ReplaySettingChanged{false}).empty());
  auto c = replay_running();
  CHECK(count_of<FinishSessions>(c.on(ReplayExited{})) == 1);  // with a respawn: once
  CHECK(count_of<FinishSessions>(c.on(ReplayExited{})) == 1);  // without one
}
TEST(tray_session_stopped_tells_once_and_blocks_the_game) {
  for (const uint32_t reason : {1u, 2u, 3u}) {
    TrayController c;
    c.on(ReplaySettingChanged{true});
    c.on(GameFront{42, L"Game"});
    c.on(ReplayState{kReplayRunning});
    CHECK((c.on(SessionStopped{reason, 42}) == std::vector<TrayAction>{NotifySessionStopped{reason}}));
    c.on(ReplaySettingsReloaded{});
    CHECK(has(c.on(ReplayState{kReplayFinishing}), SpawnReplay{42, ReplayMode::Games, 42}));
    c.on(GameExited{});
    c.on(ReplayState{kReplayFinishing});
    CHECK(has(c.on(GameFront{42, L"Game"}), SpawnReplay{42, ReplayMode::Games, 0}));
  }
  auto a = auto_running();
  a.on(GameFront{7, L"Game"});
  a.on(SessionStopped{1, 7});
  a.on(ReplaySettingsReloaded{ReplayMode::Auto});
  CHECK(has(a.on(ReplayState{kReplayFinishing}), SpawnReplay{0, ReplayMode::Auto, 7}));
  TrayController none;
  CHECK(none.on(SessionStopped{1, 42}).empty());
}
TEST(tray_session_tooltip) {
  auto c = replay_running();
  CHECK((c.on(ReplayState{kReplaySessionOn}) == std::vector<TrayAction>{SetTooltip{L"REPLAY ON " + kDash + L" Game + whole session"}}));
  CHECK((c.on(ReplayState{kReplaySessionOff}) == std::vector<TrayAction>{SetTooltip{L"REPLAY ON " + kDash + L" Game"}}));
  c.on(ReplaySettingChanged{false});
  CHECK(c.on(ReplayState{kReplaySessionOff}).empty());  // it is stopping: nothing to say any more
  auto a = auto_running();
  CHECK((a.on(ReplayState{kReplayAutoGame}) == std::vector<TrayAction>{SetTooltip{L"INSTANT REPLAY: AUTO (GAME)"}}));
  CHECK((a.on(ReplayState{kReplaySessionOn}) == std::vector<TrayAction>{SetTooltip{L"INSTANT REPLAY: AUTO (GAME) + whole session"}}));
  // The desktop is not in the session, which goes on with the game.
  CHECK((a.on(ReplayState{kReplayAutoDesktop}) == std::vector<TrayAction>{SetTooltip{L"INSTANT REPLAY: AUTO (DESKTOP)"}}));
  CHECK((a.on(ReplayState{kReplayAutoGame}) == std::vector<TrayAction>{SetTooltip{L"INSTANT REPLAY: AUTO (GAME) + whole session"}}));
}
