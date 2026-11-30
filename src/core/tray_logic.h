#pragma once
#include <string>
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

using TrayEvent = std::variant<CaptureHotkey, StopHotkey, TrayLeftClick, MenuCapture, MenuStop, MenuSettings,
                               OpenSettingsRequest, RecorderHello, RecordingStarted, RecorderResult, RecorderExited,
                               SettingsExited>;

// Actions the tray process carries out.
struct SpawnRecorder {
  std::string mode;  // region | desktop | window | screen
  bool operator==(const SpawnRecorder&) const = default;
};
struct SendStop {
  bool operator==(const SendStop&) const = default;
};
struct SpawnSettings {
  bool operator==(const SpawnSettings&) const = default;
};
struct FocusSettings {
  bool operator==(const FocusSettings&) const = default;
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
  bool operator==(const NotifyFailed&) const = default;
};

using TrayAction = std::variant<SpawnRecorder, SendStop, SpawnSettings, FocusSettings, RegisterStop, UnregisterStop,
                                IconRecording, IconIdle, NotifySaved, NotifyFailed>;

// Recorder argument for a capture action; empty for Stop.
std::string recorder_mode(HotkeyAction a);
SavedInfo to_saved_info(const RecordResultMsg& r);

// Pure tray state machine: at most one recorder and one settings child at a time.
class TrayController {
 public:
  std::vector<TrayAction> on(const TrayEvent& e);
  bool recorder_running() const { return recorder_running_; }
  bool recording() const { return recording_; }

 private:
  std::vector<TrayAction> capture(HotkeyAction a);
  std::vector<TrayAction> stop();
  std::vector<TrayAction> open_settings();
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
