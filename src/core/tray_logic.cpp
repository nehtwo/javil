#include "core/tray_logic.h"

#include <algorithm>
#include <cwchar>
#include <utility>

#include "core/replay_logic.h"

namespace javil {

bool NotifySaved::operator==(const NotifySaved& o) const {
  return info.path == o.info.path && info.duration_ms == o.info.duration_ms && info.bytes == o.info.bytes &&
         info.warnings == o.info.warnings && info.out_w == o.info.out_w && info.out_h == o.info.out_h &&
         info.fps == o.info.fps;
}

bool NotifyReplaySaved::operator==(const NotifyReplaySaved& o) const {
  return NotifySaved{info} == NotifySaved{o.info};
}

// Once, whatever else asks for it.
static void finish_sessions_first(std::vector<TrayAction>& out) {
  if (std::none_of(out.begin(), out.end(), [](const TrayAction& a) { return std::holds_alternative<FinishSessions>(a); }))
    out.insert(out.begin(), FinishSessions{});
}

std::wstring idle_tooltip() { return L"javil"; }

std::optional<TrayEvent> command_event(uint32_t command) {
  switch (command) {
    case kCommandRecord: return MenuCapture{HotkeyAction::Region};
    case kCommandStop: return MenuStop{};
    case kCommandSaveReplay: return SaveReplayHotkey{};
    default: return std::nullopt;
  }
}

CaptureState TrayController::capture_state() const {
  CaptureState s;
  s.known = true;
  s.busy = recorder_running_ || pending_ != Pending::None;
  s.recording = recording_;
  s.replay_on = replay_on_;
  s.replay_running = child_running_ && !stopping_;
  s.replay_blocked = replay_blocked();
  s.saving = save_in_flight_;
  return s;
}

std::string recorder_mode(HotkeyAction a) {
  switch (a) {
    case HotkeyAction::Region: return "region";
    case HotkeyAction::DesktopRegion: return "desktop";
    case HotkeyAction::Window: return "window";
    case HotkeyAction::FullScreen: return "screen";
    case HotkeyAction::Screenshot:
    case HotkeyAction::Gif:
    case HotkeyAction::SaveReplay:
    case HotkeyAction::Stop:
    case HotkeyAction::Draw:
    case HotkeyAction::Mark: break;
  }
  return {};
}

SavedInfo to_saved_info(const RecordResultMsg& r) {
  return SavedInfo{std::wstring(r.path, wcsnlen(r.path, MAX_PATH)), r.duration_ms, r.bytes, r.warnings,
                   r.out_w, r.out_h, r.fps};
}

bool result_path_ok(std::wstring_view path) {
  if (path.empty()) return true;
  if (path.find(L'"') != std::wstring_view::npos || path.size() < 5) return false;
  return _wcsnicmp(path.data() + path.size() - 4, L".mp4", 4) == 0;
}

std::wstring first_run_title() { return L"JAVIL IS RUNNING"; }

std::wstring first_run_body(Hotkey region) {
  std::wstring s = L"It lives in the hidden icons area.";
  if (!region.empty()) s += L" " + hotkey_display(region) + L" records a region.";
  return s;
}

std::wstring tracks_notice_title() { return L"GAME REPLAYS NOW SAVE DISCORD AND BROWSER SOUND"; }

std::wstring tracks_notice_body() {
  return L"Each is its own track. Turn off SEPARATE TRACKS in Settings to save only the game and your mic.";
}

TracksNotice tracks_notice_step(bool waits, bool replay, bool separate_tracks, bool icon_added) {
  if (!waits) return TracksNotice::Wait;
  if (!separate_tracks) return TracksNotice::Drop;
  return replay && icon_added ? TracksNotice::Show : TracksNotice::Wait;
}

bool startup_shows_intro(bool autostart, bool skip_intro) { return !autostart && !skip_intro; }

std::vector<TrayAction> TrayController::on(const TrayEvent& e) {
  if (auto* p = std::get_if<CaptureHotkey>(&e)) {
    if (p->action == HotkeyAction::SaveReplay) return save_replay();
    return capture(p->action);
  }
  if (auto* p = std::get_if<MenuCapture>(&e)) return capture(p->action);
  if (std::holds_alternative<TrayLeftClick>(e)) {
    return recorder_running_ ? stop() : capture(HotkeyAction::Region);
  }
  if (std::holds_alternative<StopHotkey>(e) || std::holds_alternative<MenuStop>(e)) {
    if (pending_ != Pending::None) {  // Stop during a pause, before the capture spawned: cancel it
      pending_ = Pending::None;
      pending_mode_.clear();
      return {};
    }
    return stop();
  }
  if (std::holds_alternative<DrawHotkey>(e)) return recorder_running_ ? std::vector<TrayAction>{SendDraw{}} : std::vector<TrayAction>{};
  if (std::holds_alternative<MarkHotkey>(e)) {
    if (recording_) return {SendMark{false}};
    return child_running_ && !stopping_ ? std::vector<TrayAction>{SendMark{true}} : std::vector<TrayAction>{};
  }
  if (std::holds_alternative<MenuSettings>(e) || std::holds_alternative<OpenSettingsRequest>(e)) {
    return open_settings();
  }
  if (std::holds_alternative<StartupIntro>(e)) return settings_running_ ? std::vector<TrayAction>{} : open_settings(true);
  if (std::holds_alternative<RecorderHello>(e)) {
    if (!recorder_running_) return {};
    hello_ = true;
    if (stop_pending_) {
      stop_pending_ = false;
      return {SendStop{}};
    }
    return {};
  }
  if (std::holds_alternative<RecordingStarted>(e)) {
    if (!recorder_running_ || recording_) return {};
    recording_ = true;
    return {IconRecording{}};
  }
  if (auto* p = std::get_if<RecorderResult>(&e)) {
    if (!recorder_running_) return {};
    result_ = p->msg;
    result_.path[MAX_PATH - 1] = L'\0';
    have_result_ = true;
    return {};
  }
  if (std::holds_alternative<RecorderExited>(e)) return recorder_exited();
  if (std::holds_alternative<SettingsExited>(e)) {
    settings_running_ = false;
    return {};
  }
  if (auto* p = std::get_if<GameFront>(&e)) return game_front(*p);
  if (std::holds_alternative<GameExited>(e)) return game_exited();
  if (std::holds_alternative<GameLeftFront>(e)) {  // never stops a child
    if (game_known_) focus_lost_ = true;
    if (mode_ == ReplayMode::Auto) return send_target(0);
    return {};
  }
  if (std::holds_alternative<SaveReplayHotkey>(e)) return save_replay();
  if (std::holds_alternative<ReplayHello>(e)) return {};  // the tray stores the window; the tooltip waits for Running
  if (auto* p = std::get_if<ReplayState>(&e)) return replay_state(p->state);
  if (auto* p = std::get_if<ReplaySaved>(&e)) return replay_saved(p->msg);
  if (std::holds_alternative<ReplayExited>(e)) return replay_exited(false);
  if (auto* p = std::get_if<SessionStopped>(&e)) {
    if (!child_) return {};
    no_session_pid_ = p->pid;
    return {NotifySessionStopped{p->reason}};
  }
  if (std::holds_alternative<ReplayStopTimeout>(e)) return replay_timeout();
  if (std::holds_alternative<GifExited>(e)) {
    gif_running_ = false;
    return try_start();
  }
  if (auto* p = std::get_if<ReplaySettingChanged>(&e)) {
    std::vector<TrayAction> out = setting_changed(*p);
    if (!std::exchange(started_, true)) finish_sessions_first(out);
    return out;
  }
  if (std::holds_alternative<ReplaySaveTimeout>(e)) return save_timeout();
  if (std::holds_alternative<DesktopRetry>(e)) {  // only the cant-capture block, only in DESKTOP and AUTO mode
    if (!desktop_cant_blocked()) return {};
    cant_blocked_ = false;
    return try_start();
  }
  if (auto* p = std::get_if<ReplaySettingsReloaded>(&e)) {
    set_mode(p->mode);
    nogpu_blocked_ = false;
    if (replay_films_screen(mode_)) cant_blocked_ = disk_blocked_ = false, failed_count_ = 0;  // a Settings save is a new try
    if (!replay_on_) return {};
    if (!child_) return try_start();
    return stop_child();  // ReplayExited starts it again
  }
  return {};
}

std::vector<TrayAction> TrayController::setting_changed(const ReplaySettingChanged& e) {
  replay_on_ = e.on;
  set_mode(e.mode);
  if (!e.on) {
    std::vector<TrayAction> out = stop_child();
    if (!child_ && !tooltip_.empty()) set_tooltip(out, {});
    return out;
  }
  nogpu_blocked_ = false;
  if (replay_films_screen(mode_)) cant_blocked_ = disk_blocked_ = false, failed_count_ = 0;  // a new try
  if (child_ && child_mode_ != mode_) return stop_child();  // its end starts it in the new mode
  return try_start();  // with a child still on its way out, its end starts again
}

void TrayController::show_running(std::vector<TrayAction>& out) {
  set_tooltip(out, child_mode_ == ReplayMode::Auto      ? replay_tooltip_auto(auto_game_, session_on_)
                   : replay_films_screen(child_mode_) ? replay_tooltip_desktop()
                                                      : replay_tooltip_on(child_name_, session_on_));
}

void TrayController::set_tooltip(std::vector<TrayAction>& out, std::wstring text) {
  tooltip_ = text;
  tooltip_failure_ = false;
  out.push_back(SetTooltip{text.empty() ? idle_tooltip() : std::move(text)});
}

std::vector<TrayAction> TrayController::stop_child() {
  if (!child_ || stopping_) return {};
  stopping_ = true;
  child_running_ = false;
  std::vector<TrayAction> out{SendReplayStop{}};
  if (!save_in_flight_) {  // with a save in flight the timer starts at ReplaySaved
    timer_started_ = true;
    out.push_back(StartReplayStopTimer{});
  } else if (save_timed_out_) {
    out.push_back(StartReplaySaveTimer{});  // its first limit already passed; bound the wait again
  }
  return out;
}

std::vector<TrayAction> TrayController::pause_replay() {
  if (stopping_ && released_) return take_pending();  // it already let go of the capture
  return stop_child();
}

std::vector<TrayAction> TrayController::take_pending() {
  Pending p = pending_;
  pending_ = Pending::None;
  if (p == Pending::Gif) {
    gif_running_ = true;
    return {SpawnGif{}};
  }
  if (p == Pending::Recorder) {
    std::string mode = std::move(pending_mode_);
    pending_mode_.clear();
    recorder_running_ = true;
    hello_ = stop_pending_ = recording_ = have_result_ = false;
    result_ = {};
    return {SpawnRecorder{std::move(mode)}, RegisterStop{}};
  }
  return {};
}

void TrayController::set_mode(ReplayMode mode) {
  if (mode == mode_) return;
  mode_ = mode;
  cant_blocked_ = disk_blocked_ = false;
  failed_count_ = 0;
}

std::vector<TrayAction> TrayController::try_start() {
  const bool screen = replay_films_screen(mode_);
  if (!replay_on_ || !(screen || game_known_) || child_ || recorder_running_ || gif_running_ || pending_ != Pending::None) return {};
  if (nogpu_blocked_ || failed_count_ >= 2) return {};
  const uint32_t pid = screen ? 0 : game_pid_;
  if (cant_blocked_ && cant_pid_ == pid) return {};
  if (disk_blocked_ && disk_pid_ == pid) return {};
  child_ = true;
  child_mode_ = mode_;
  child_pid_ = pid;
  child_name_ = screen ? std::wstring() : game_name_;
  sent_target_ = 0;  // an AUTO child starts on the desktop; Running brings the front game again
  child_running_ = stopping_ = released_ = timer_started_ = save_in_flight_ = save_timed_out_ = false;
  auto_game_ = session_on_ = false;
  last_state_ = 0;
  return {FinishSessions{}, SpawnReplay{pid, mode_, no_session_pid_}};
}

std::vector<TrayAction> TrayController::send_target(uint32_t pid) {
  if (!child_ || !child_running_ || stopping_ || pid == sent_target_) return {};
  sent_target_ = pid;
  return {SendReplayTarget{pid}};
}

std::vector<TrayAction> TrayController::game_front(const GameFront& g) {
  if (mode_ == ReplayMode::Auto) {  // tracked like GAMES, but it only steers the one child; nothing starts or stops
    if (game_known_ && g.pid != focus_pid_) return {};  // one game is tracked until its process ends
    focus_lost_ = false;
    game_known_ = true;
    game_pid_ = focus_pid_ = g.pid;
    game_name_ = g.name;
    return send_target(g.pid);
  }
  if (mode_ == ReplayMode::Desktop) {  // remembered for a switch back to GAMES; never starts, stops or retargets the desktop child
    if (!game_known_ || g.pid == focus_pid_) {
      game_known_ = true;
      game_pid_ = focus_pid_ = g.pid;
      game_name_ = g.name;
    }
    return {};
  }
  if (game_known_ && g.pid != focus_pid_) return {};  // one game is tracked until its process ends
  if (!game_known_) failed_count_ = 0;
  if (focus_lost_) {  // it left the front and came back: a new focus
    focus_lost_ = false;
    failed_count_ = 0;
    if (cant_blocked_ && cant_pid_ == g.pid) cant_blocked_ = false;
  }
  game_known_ = true;
  game_pid_ = focus_pid_ = g.pid;
  game_name_ = g.name;
  return try_start();
}

std::vector<TrayAction> TrayController::game_exited() {
  game_known_ = focus_lost_ = false;
  no_session_pid_ = 0;
  if (mode_ == ReplayMode::Auto) return send_target(0);
  if (mode_ == ReplayMode::Desktop) return {};
  cant_blocked_ = disk_blocked_ = false;
  failed_count_ = 0;
  std::vector<TrayAction> out = stop_child();  // the child also exits on its own; a second Stop is harmless
  set_tooltip(out, {});
  return out;
}

std::vector<TrayAction> TrayController::replay_state(uint32_t state) {
  if (!child_) return {};
  std::vector<TrayAction> out;
  switch (state) {
    case kReplayRunning:
      if (stopping_ || released_) return {};
      child_running_ = true;
      show_running(out);
      if (child_mode_ == ReplayMode::Auto && game_known_ && !focus_lost_) {  // paused or restarted with a game in front
        for (auto& a : send_target(game_pid_)) out.push_back(std::move(a));
      }
      break;
    case kReplayAutoGame:  // informational: which phase the AUTO child films
    case kReplayAutoDesktop:
      if (child_mode_ != ReplayMode::Auto || stopping_ || released_) return {};
      auto_game_ = state == kReplayAutoGame;
      show_running(out);
      break;
    case kReplaySessionOn:  // informational too
    case kReplaySessionOff:
      session_on_ = state == kReplaySessionOn;
      if (child_running_) show_running(out);
      break;
    case kReplayFinishing: return replay_exited(true);
    case kReplayNoGpu:
    case kReplayDiskFull:
    case kReplayCantCapture:
    case kReplayFailed: {
      last_state_ = state;
      child_running_ = false;
      std::wstring t = state == kReplayNoGpu       ? L"REPLAY OFF \u2014 NO GPU ENCODER"
                       : state == kReplayDiskFull  ? L"REPLAY OFF \u2014 DISK FULL"
                       : state == kReplayCantCapture && !replay_films_screen(child_mode_) ? replay_tooltip_cant_capture(child_name_)
                                                     : L"REPLAY OFF";
      set_tooltip(out, std::move(t));
      tooltip_failure_ = true;
      break;
    }
    case kReplayMonitorChanged:  // not a failure: it exits and try_start respawns it
      last_state_ = state;
      child_running_ = false;
      break;
    case kReplayReleased:
      if (released_) return {};
      released_ = true;
      child_running_ = false;
      if (!tooltip_failure_ && !tooltip_.empty()) set_tooltip(out, {});
      for (auto& a : take_pending()) out.push_back(std::move(a));
      break;
    default: break;
  }
  return out;
}

std::vector<TrayAction> TrayController::replay_saved(const RecordResultMsg& m) {
  save_in_flight_ = save_timed_out_ = false;
  std::vector<TrayAction> out;
  if (m.ok) {
    out.push_back(NotifyReplaySaved{to_saved_info(m)});
  } else if (m.warnings & NothingBuffered) {
    out.push_back(NotifyNoReplay{true});
  } else {
    out.push_back(NotifyReplayFailed{m.warnings});
  }
  if (child_ && stopping_ && !timer_started_) {
    timer_started_ = true;
    out.push_back(StartReplayStopTimer{});
  }
  return out;
}

std::vector<TrayAction> TrayController::replay_timeout() {
  if (!child_ || !stopping_) return {};  // stale: the child is gone
  std::vector<TrayAction> out{KillReplay{}};
  for (auto& a : take_pending()) out.push_back(std::move(a));
  return out;
}

std::vector<TrayAction> TrayController::save_timeout() {
  if (!save_in_flight_) return {};  // stale: the save ended
  // Not stopping: the save is only slow. No balloon; its own result (or the child's exit) is the one message.
  if (!child_ || !stopping_) {
    save_timed_out_ = true;
    return {};
  }
  save_in_flight_ = save_timed_out_ = false;
  // It was only waiting for this save to exit, and the limit is up: the clip is lost.
  std::vector<TrayAction> out{NotifyReplayFailed{RecorderFailed}};
  for (auto& a : replay_timeout()) out.push_back(std::move(a));
  return out;
}

std::vector<TrayAction> TrayController::replay_exited(bool finishing) {
  if (!child_) return {};
  std::vector<TrayAction> out;
  if (save_in_flight_) out.push_back(NotifyReplayFailed{RecorderFailed});  // it ended without a word on the save
  uint32_t state = last_state_;
  if (!state && !stopping_) state = kReplayFailed;  // an unexpected exit with no word
  const bool stale = child_mode_ != mode_;  // started in the old mode: its failures don't count in the new one
  if (state == kReplayCantCapture && !stale) {
    cant_blocked_ = true;
    cant_pid_ = child_pid_;
  } else if (state == kReplayNoGpu) {
    nogpu_blocked_ = true;
  } else if (state == kReplayDiskFull && !stale) {
    disk_blocked_ = true;
    disk_pid_ = child_pid_;
  } else if (state == kReplayFailed && !stale) {
    ++failed_count_;
    if (last_state_ == 0) {
      set_tooltip(out, L"REPLAY OFF");
      tooltip_failure_ = true;
    }
  } else if (!tooltip_failure_ && !tooltip_.empty()) {
    set_tooltip(out, {});
  }
  child_ = child_running_ = stopping_ = released_ = timer_started_ = save_in_flight_ = save_timed_out_ = false;
  last_state_ = 0;
  for (auto& a : pending_ != Pending::None ? take_pending() : try_start()) out.push_back(std::move(a));
  if (!finishing) finish_sessions_first(out);
  return out;
}

std::vector<TrayAction> TrayController::save_replay() {
  if (save_in_flight_) return {};
  if (!child_ || !child_running_ || stopping_) return {NotifyNoReplay{}};
  save_in_flight_ = true;
  return {SendSaveReplay{}, StartReplaySaveTimer{}};
}

std::vector<TrayAction> TrayController::capture(HotkeyAction a) {
  // A screenshot is its own short-lived process, independent of any recording (it allows only one of itself).
  if (a == HotkeyAction::Screenshot) return {SpawnShot{}};
  if (a == HotkeyAction::Gif) {  // the same, recording a short GIF (pressed again, it stops)
    if (pending_ != Pending::None) return {};
    if (child_) {  // the replay stops first; the GIF starts when it lets go
      pending_ = Pending::Gif;
      return pause_replay();
    }
    gif_running_ = true;
    return {SpawnGif{}};
  }
  std::string mode = recorder_mode(a);
  if (recorder_running_ || mode.empty() || pending_ != Pending::None) return {};  // other capture keys are ignored
  if (child_) {
    pending_ = Pending::Recorder;
    pending_mode_ = std::move(mode);
    return pause_replay();
  }
  recorder_running_ = true;
  hello_ = stop_pending_ = recording_ = have_result_ = false;
  result_ = {};
  return {SpawnRecorder{std::move(mode)}, RegisterStop{}};
}

std::vector<TrayAction> TrayController::stop() {
  if (!recorder_running_) return {};
  if (!hello_) {  // the recorder has no window yet: deliver Stop when it says hello
    stop_pending_ = true;
    return {};
  }
  return {SendStop{}};
}

std::vector<TrayAction> TrayController::open_settings(bool intro) {
  if (settings_running_) return {FocusSettings{}};
  settings_running_ = true;
  return {SpawnSettings{intro}};
}

std::vector<TrayAction> TrayController::recorder_exited() {
  if (!recorder_running_) return {};
  std::vector<TrayAction> out{UnregisterStop{}, IconIdle{}};
  if (!have_result_) {
    out.push_back(NotifyFailed{0});  // exited without reporting: crashed or was killed
  } else if (result_.ok) {
    out.push_back(NotifySaved{to_saved_info(result_)});
  } else if (result_.path[0] != L'\0' || result_.warnings != 0) {
    out.push_back(NotifyFailed{result_.warnings});
  }  // ok=0, no path, no warnings: the picker was cancelled
  recorder_running_ = hello_ = stop_pending_ = recording_ = have_result_ = false;
  result_ = {};
  for (auto& a : try_start()) out.push_back(std::move(a));  // the game is still up: the replay carries on
  return out;
}

}  // namespace javil
