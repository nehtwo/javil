#pragma once
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/format.h"
#include "core/hotkey.h"
#include "core/ipc.h"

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

using TrayEvent = std::variant<CaptureHotkey, StopHotkey, DrawHotkey, TrayLeftClick, MenuCapture, MenuStop, MenuSettings,
                               OpenSettingsRequest, StartupIntro, RecorderHello, RecordingStarted, RecorderResult,
                               RecorderExited, SettingsExited>;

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
struct SpawnGif {  // javil.exe --gif: select, record and annotate a GIF; stops the one recording if there is one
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

using TrayAction = std::variant<SpawnRecorder, SendStop, SendDraw, SpawnSettings, FocusSettings, SpawnShot, SpawnGif,
                                RegisterStop, UnregisterStop, IconRecording, IconIdle, NotifySaved, NotifyFailed>;

// Recorder argument for a capture action; empty for Stop.
std::string recorder_mode(HotkeyAction a);
SavedInfo to_saved_info(const RecordResultMsg& r);
// A result's path the tray may act on: empty (a cancel or a failure before any file), or a .mp4 (any case) with
// no `"` in it, since it ends up on explorer.exe's command line.
bool result_path_ok(std::wstring_view path);
// The one notification on the first run (no settings.ini when the tray started). `region` is the Region hotkey.
std::wstring first_run_title();
std::wstring first_run_body(Hotkey region);

// Pure tray state machine: at most one recorder and one settings child at a time.
class TrayController {
 public:
  std::vector<TrayAction> on(const TrayEvent& e);
  bool recorder_running() const { return recorder_running_; }
  bool recording() const { return recording_; }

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
};

}  // namespace javil
