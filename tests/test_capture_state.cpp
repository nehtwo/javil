#include "check.h"
#include "core/capture_state.h"
#include "core/tray_logic.h"

using namespace javil;
using V = std::vector<std::wstring>;

TEST(capture_state_survives_the_message) {
  CHECK(!unpack_state(0).known);  // no tray, or one that does not know the question
  for (int bits = 0; bits < 64; ++bits) {
    CaptureState s;
    s.known = true;
    s.busy = bits & 1, s.recording = bits & 2, s.replay_on = bits & 4;
    s.replay_running = bits & 8, s.replay_blocked = bits & 16, s.saving = bits & 32;
    s.seconds = bits * 1000;
    CHECK(unpack_state(pack_state(s)) == s);
  }
  CaptureState s;
  s.known = true;
  s.seconds = 1 << 30;
  CHECK(unpack_state(pack_state(s)).seconds > 86400 * 30 && unpack_state(pack_state(s)).known);
}

TEST(capture_line_says_what_replay_does) {
  constexpr uint64_t kFree = 48ull << 30;
  CaptureState s;
  CHECK(capture_line(s, ReplayMode::Games, 10, kFree) == (V{L"JAVIL IS NOT RUNNING", L"48 GB FREE"}));
  s.known = true;
  CHECK(capture_line(s, ReplayMode::Games, 10, kFree) == (V{L"REPLAY OFF", L"48 GB FREE"}));
  s.replay_on = true;
  CHECK(capture_line(s, ReplayMode::Games, 10, {}) == (V{L"REPLAY WAITS FOR A GAME"}));
  CHECK(capture_line(s, ReplayMode::Auto, 10, {}) == (V{L"REPLAY STARTS"}));
  s.busy = true;
  CHECK(capture_line(s, ReplayMode::Games, 10, {}) == (V{L"REPLAY PAUSED"}));
  s.busy = false;
  s.replay_running = true;
  CHECK(capture_line(s, ReplayMode::Desktop, 20, 300'000'000) == (V{L"REPLAY ON", L"LAST 20 MIN", L"286 MB FREE"}));
  s.replay_running = false;
  s.replay_blocked = true;
  CHECK(capture_line(s, ReplayMode::Games, 10, {}) == (V{L"REPLAY STOPPED"}));
}

TEST(capture_buttons_work_when_they_can) {
  CaptureState s;
  CHECK(record_button(s) == RecordButton::Off && !can_save_replay(s));
  s.known = true;
  CHECK(record_button(s) == RecordButton::Record && !can_save_replay(s));
  s.replay_running = true;
  CHECK(can_save_replay(s));
  s.saving = true;
  CHECK(!can_save_replay(s));
  s.busy = true;  // picking what to record
  CHECK(record_button(s) == RecordButton::Off);
  s.recording = true;
  CHECK(record_button(s) == RecordButton::Stop);
}

TEST(tray_tells_its_capture_state) {
  TrayController c;
  CaptureState s;
  s.known = true;
  CHECK(c.capture_state() == s);
  c.on(ReplaySettingChanged{true, ReplayMode::Desktop});
  s.replay_on = true;
  CHECK(c.capture_state() == s);  // its process is starting
  c.on(ReplayState{kReplayRunning});
  s.replay_running = true;
  CHECK(c.capture_state() == s);
  c.on(SaveReplayHotkey{});
  s.saving = true;
  CHECK(c.capture_state() == s);
  c.on(*command_event(kCommandRecord));  // the replay has to let go first
  s.replay_running = false;
  s.busy = true;
  CHECK(c.capture_state() == s);
  c.on(ReplaySaved{});
  c.on(ReplayState{kReplayReleased});
  c.on(ReplayExited{});
  c.on(RecorderHello{});
  c.on(RecordingStarted{});
  s.saving = false;
  s.recording = true;
  CHECK(c.capture_state() == s);
}

TEST(tray_takes_settings_commands) {
  CHECK(!command_event(0) && !command_event(4));
  CHECK(*command_event(kCommandRecord) == TrayEvent{MenuCapture{HotkeyAction::Region}});
  CHECK(*command_event(kCommandStop) == TrayEvent{MenuStop{}});
  CHECK(*command_event(kCommandSaveReplay) == TrayEvent{SaveReplayHotkey{}});
  TrayController c;
  CHECK(c.on(*command_event(kCommandStop)).empty());  // never starts one, as a click on the icon would
}
