#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/capture_state.h"
#include "core/format.h"
#include "core/hotkey.h"
#include "core/ipc.h"
#include "core/settings.h"

namespace javil {

// Events the tray process feeds to the controller.
struct CaptureHotkey {
  HotkeyAction action;
  bool operator==(const CaptureHotkey&) const = default;
};
struct StopHotkey {
  bool operator==(const StopHotkey&) const = default;
};
struct DrawHotkey {
  bool operator==(const DrawHotkey&) const = default;
};
struct MarkHotkey {
  bool operator==(const MarkHotkey&) const = default;
};
struct TrayLeftClick {
  bool operator==(const TrayLeftClick&) const = default;
};
struct MenuCapture {
  HotkeyAction action;
  bool operator==(const MenuCapture&) const = default;
};
struct MenuStop {
  bool operator==(const MenuStop&) const = default;
};
struct MenuSettings {
  bool operator==(const MenuSettings&) const = default;
};
struct OpenSettingsRequest {  // a second javil.exe was launched
  bool operator==(const OpenSettingsRequest&) const = default;
};
struct StartupIntro {  // javil was started by hand (not by Windows at sign-in)
  bool operator==(const StartupIntro&) const = default;
};
struct RecorderHello {
  bool operator==(const RecorderHello&) const = default;
};
struct RecordingStarted {
  bool operator==(const RecordingStarted&) const = default;
};
struct RecorderResult {
  RecordResultMsg msg;
  bool operator==(const RecorderResult&) const = default;
};
struct RecorderExited {
  bool operator==(const RecorderExited&) const = default;
};
struct SettingsExited {
  bool operator==(const SettingsExited&) const = default;
};
struct GameFront {  // a recognised game is in front (sent on every poll while it is)
  uint32_t pid = 0;
  std::wstring name;
  bool operator==(const GameFront&) const = default;
};
struct GameExited {  // the tracked game's process ended
  bool operator==(const GameExited&) const = default;
};
struct GameLeftFront {  // a poll found a non-game in front after the game; never stops the replay
  bool operator==(const GameLeftFront&) const = default;
};
struct SaveReplayHotkey {
  bool operator==(const SaveReplayHotkey&) const = default;
};
struct ReplayHello {
  bool operator==(const ReplayHello&) const = default;
};
struct ReplayState {  // kReplay* (core/ipc.h). kReplayFinishing: the tray has let go of the process, which ends on its own
  uint32_t state = 0;
  bool operator==(const ReplayState&) const = default;
};
struct ReplaySaved {
  RecordResultMsg msg;
  bool operator==(const ReplaySaved&) const = default;
};
struct SessionStopped {  // SessionStoppedMsg
  uint32_t reason = 0, pid = 0;
  bool operator==(const SessionStopped&) const = default;
};
struct ReplayExited {  // without kReplayFinishing: killed, or it crashed
  bool operator==(const ReplayExited&) const = default;
};
struct ReplayStopTimeout {
  bool operator==(const ReplayStopTimeout&) const = default;
};
struct GifExited {
  bool operator==(const GifExited&) const = default;
};
struct ReplaySettingChanged {  // the replay switch changed
  bool on = false;
  ReplayMode mode = ReplayMode::Games;  // DESKTOP and AUTO need no game to start
  bool operator==(const ReplaySettingChanged&) const = default;
};
struct DesktopRetry {  // the screen may be capturable again (display change, unlock, a timer): clears a screen-mode cant-capture block
  bool operator==(const DesktopRetry&) const = default;
};
struct ReplaySaveTimeout {  // a save outlived replay_save_limit_ms
  bool operator==(const ReplaySaveTimeout&) const = default;
};
struct ReplaySettingsReloaded {  // settings.ini was reloaded: the replay process reads it at start, so it restarts
  ReplayMode mode = ReplayMode::Games;
  bool operator==(const ReplaySettingsReloaded&) const = default;
};

// Whether starting javil opens the intro and then Settings: a start by hand does, unless SKIP INTRO is on; the start at
// sign-in (--autostart) never does.
bool startup_shows_intro(bool autostart, bool skip_intro);

using TrayEvent = std::variant<CaptureHotkey, StopHotkey, DrawHotkey, MarkHotkey, TrayLeftClick, MenuCapture, MenuStop, MenuSettings,
                               OpenSettingsRequest, StartupIntro, RecorderHello, RecordingStarted, RecorderResult,
                               RecorderExited, SettingsExited, GameFront, GameExited, GameLeftFront, SaveReplayHotkey, ReplayHello, ReplayState,
                               ReplaySaved, ReplayExited, ReplayStopTimeout, GifExited, ReplaySettingChanged,
                               ReplaySettingsReloaded, ReplaySaveTimeout, DesktopRetry, SessionStopped>;

// Actions the tray process carries out.
struct SpawnRecorder {
  std::string mode;  // region | desktop | window | screen
  bool operator==(const SpawnRecorder&) const = default;
};
struct SendStop {
  bool operator==(const SendStop&) const = default;
};
struct SendDraw {
  bool operator==(const SendDraw&) const = default;
};
struct SendMark {  // MARK A MOMENT, to the recorder or the replay process
  bool replay = false;
  bool operator==(const SendMark&) const = default;
};
struct SpawnSettings {
  bool intro = false;  // play the start-up intro before Settings opens
  bool operator==(const SpawnSettings&) const = default;
};
struct FocusSettings {
  bool operator==(const FocusSettings&) const = default;
};
struct SpawnShot {  // javil.exe --shot: select, capture and annotate a screenshot
  bool operator==(const SpawnShot&) const = default;
};
struct SpawnGif {  // javil.exe --gif: select, record and annotate a GIF; the tray keeps the handle (GifExited at its end)
  bool operator==(const SpawnGif&) const = default;
};
struct RegisterStop {
  bool operator==(const RegisterStop&) const = default;
};
struct UnregisterStop {
  bool operator==(const UnregisterStop&) const = default;
};
struct IconRecording {
  bool operator==(const IconRecording&) const = default;
};
struct IconIdle {
  bool operator==(const IconIdle&) const = default;
};
struct NotifySaved {
  SavedInfo info;
  bool operator==(const NotifySaved& o) const;
};
struct NotifyFailed {
  uint32_t warnings = 0;  // the failed result's Warning bits; 0 when the recorder exited without a result
  bool operator==(const NotifyFailed&) const = default;
};
struct SpawnReplay {  // javil.exe --replay <pid>, or --replay desktop / auto (pid 0)
  uint32_t pid = 0;
  ReplayMode mode = ReplayMode::Games;
  uint32_t no_session_pid = 0;  // --no-session: a game whose session was stopped
  bool operator==(const SpawnReplay&) const = default;
};
struct FinishSessions {  // javil.exe --finish-sessions, when a crash or a kill left one
  bool operator==(const FinishSessions&) const = default;
};
struct NotifySessionStopped {
  uint32_t reason = 0;
  bool operator==(const NotifySessionStopped&) const = default;
};
struct SendReplayTarget {  // tell the AUTO child the front game's pid, or 0 for none
  uint32_t pid = 0;
  bool operator==(const SendReplayTarget&) const = default;
};
struct SendReplayStop {
  bool operator==(const SendReplayStop&) const = default;
};
struct SendSaveReplay {
  bool operator==(const SendSaveReplay&) const = default;
};
struct StartReplaySaveTimer {  // replay_save_limit_ms, then ReplaySaveTimeout; the tray cancels it when the
                              // save ends (ReplaySaved) or the child exits
  bool operator==(const StartReplaySaveTimer&) const = default;
};
struct KillReplay {
  bool operator==(const KillReplay&) const = default;
};
struct StartReplayStopTimer {  // 3 s, then ReplayStopTimeout
  bool operator==(const StartReplayStopTimer&) const = default;
};
struct SetTooltip {  // the tray icon's tooltip; idle_tooltip() is the resting text
  std::wstring text;
  bool operator==(const SetTooltip&) const = default;
};
struct NotifyReplaySaved {
  SavedInfo info;
  bool operator==(const NotifyReplaySaved& o) const;
};
struct NotifyNoReplay {
  bool nothing_buffered = false;  // the child runs but has nothing buffered yet
  bool operator==(const NotifyNoReplay&) const = default;
};
struct NotifyReplayFailed {
  uint32_t warnings = 0;  // the failed save's Warning bits (DiskFull -> NOT ENOUGH DISK SPACE)
  bool operator==(const NotifyReplayFailed&) const = default;
};

using TrayAction = std::variant<SpawnRecorder, SendStop, SendDraw, SendMark, SpawnSettings, FocusSettings, SpawnShot, SpawnGif,
                                RegisterStop, UnregisterStop, IconRecording, IconIdle, NotifySaved, NotifyFailed,
                                SpawnReplay, SendReplayTarget, SendReplayStop, SendSaveReplay, StartReplaySaveTimer, KillReplay, StartReplayStopTimer,
                                SetTooltip, NotifyReplaySaved, NotifyNoReplay, NotifyReplayFailed, FinishSessions, NotifySessionStopped>;

// What a kCommand* from Settings does; nothing for an unknown one.
std::optional<TrayEvent> command_event(uint32_t command);

// Recorder argument for a capture action; empty for Stop.
std::string recorder_mode(HotkeyAction a);
SavedInfo to_saved_info(const RecordResultMsg& r);
// A result's path the tray may act on: empty (a cancel or a failure before any file), or a .mp4 (any case) with
// no `"` in it, since it ends up on explorer.exe's command line.
bool result_path_ok(std::wstring_view path);
// The one notification on the first run (no settings.ini when the tray started). `region` is the Region hotkey.
std::wstring idle_tooltip();
std::wstring first_run_title();
std::wstring first_run_body(Hotkey region);
// The one notification after migrate_track_layout, for people who use instant replay.
std::wstring tracks_notice_title();
std::wstring tracks_notice_body();
// What to do about it now: Drop it unseen when SEPARATE TRACKS was turned off meanwhile, since it is not true then.
enum class TracksNotice { Wait, Show, Drop };
TracksNotice tracks_notice_step(bool waits, bool replay, bool separate_tracks, bool icon_added);

// Pure tray state machine: at most one recorder and one settings child at a time.
class TrayController {
 public:
  std::vector<TrayAction> on(const TrayEvent& e);
  bool recorder_running() const { return recorder_running_; }
  // Replay is on but a block (no GPU encoder, cant capture, disk full, repeated failures) keeps it from starting.
  bool replay_blocked() const {
    return replay_on_ && (nogpu_blocked_ || cant_blocked_ || disk_blocked_ || failed_count_ >= 2);
  }
  // A screen-filming replay (DESKTOP or AUTO) is on and blocked because the main monitor could not be captured
  // (the tray retries it).
  bool desktop_cant_blocked() const { return replay_on_ && replay_films_screen(mode_) && cant_blocked_; }
  bool replay_nogpu_blocked() const { return replay_on_ && nogpu_blocked_; }
  bool recording() const { return recording_; }
  bool replay_child() const { return child_; }  // a replay process exists (also while it stops)
  bool save_in_flight() const { return save_in_flight_; }
  CaptureState capture_state() const;  // without the seconds

 private:
  std::vector<TrayAction> capture(HotkeyAction a);
  std::vector<TrayAction> stop();
  std::vector<TrayAction> open_settings(bool intro = false);
  std::vector<TrayAction> recorder_exited();

  bool recorder_running_ = false;
  bool hello_ = false;         // the recorder's window is known
  bool stop_pending_ = false;  // Stop arrived before Hello
  bool recording_ = false;
  bool have_result_ = false;
  RecordResultMsg result_{};
  bool settings_running_ = false;

  // Instant replay. One child at a time, until ReplayExited (even while it stops).
  enum class Pending { None, Recorder, Gif };
  std::vector<TrayAction> game_front(const GameFront& g);
  std::vector<TrayAction> game_exited();
  void set_mode(ReplayMode mode);  // a mode change drops the per-target blocks
  std::vector<TrayAction> send_target(uint32_t pid);  // AUTO: SendReplayTarget when the child is up and pid is news
  std::vector<TrayAction> replay_state(uint32_t state);
  std::vector<TrayAction> replay_saved(const RecordResultMsg& m);
  std::vector<TrayAction> replay_exited(bool finishing);  // finishing: it sees to its session itself
  std::vector<TrayAction> setting_changed(const ReplaySettingChanged& e);
  void show_running(std::vector<TrayAction>& out);  // the tooltip while the child runs
  std::vector<TrayAction> replay_timeout();
  std::vector<TrayAction> save_timeout();
  std::vector<TrayAction> save_replay();
  std::vector<TrayAction> stop_child();      // SendReplayStop (+ the kill timer unless a save is in flight)
  std::vector<TrayAction> pause_replay();    // stop the child, or start the capture if it already let go
  std::vector<TrayAction> take_pending();    // starts the paused recording or GIF, once
  std::vector<TrayAction> try_start();       // SpawnReplay when every condition holds
  void set_tooltip(std::vector<TrayAction>& out, std::wstring text);

  bool replay_on_ = false;
  ReplayMode mode_ = ReplayMode::Games;        // the replay mode setting
  ReplayMode child_mode_ = ReplayMode::Games;  // the running child was started in this mode
  uint32_t sent_target_ = 0;  // the last game pid sent to the AUTO child (0: none, its start)
  bool game_known_ = false;
  uint32_t game_pid_ = 0;
  std::wstring game_name_;
  bool child_ = false;
  uint32_t child_pid_ = 0;
  std::wstring child_name_;
  bool child_running_ = false;  // Running received, not yet stopped
  bool stopping_ = false;       // Stop was sent
  bool released_ = false;       // Released received
  bool timer_started_ = false;
  bool save_in_flight_ = false;
  bool save_timed_out_ = false;  // the save passed its time limit but is still running
  bool focus_lost_ = false;     // the game left the front; its next GameFront is a new focus
  uint32_t last_state_ = 0;
  bool auto_game_ = false;   // the AUTO child films the game
  bool session_on_ = false;  // and the game's whole session is being recorded
  uint32_t no_session_pid_ = 0;  // the game whose session was stopped, until it ends
  bool started_ = false;     // the first ReplaySettingChanged, the tray's start, has come
  Pending pending_ = Pending::None;
  std::string pending_mode_;
  bool gif_running_ = false;
  std::wstring tooltip_;
  bool tooltip_failure_ = false;
  // Respawn policy.
  bool cant_blocked_ = false;
  uint32_t cant_pid_ = 0;
  bool nogpu_blocked_ = false;
  bool disk_blocked_ = false;
  uint32_t disk_pid_ = 0;
  uint32_t failed_count_ = 0;  // failures in this game focus; one respawn is allowed
  uint32_t focus_pid_ = 0;
};

}  // namespace javil
