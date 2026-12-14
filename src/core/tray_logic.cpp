#include "core/tray_logic.h"

#include <cwchar>

namespace javil {

bool NotifySaved::operator==(const NotifySaved& o) const {
  return info.path == o.info.path && info.duration_ms == o.info.duration_ms && info.bytes == o.info.bytes &&
         info.warnings == o.info.warnings && info.out_w == o.info.out_w && info.out_h == o.info.out_h &&
         info.fps == o.info.fps;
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
    case HotkeyAction::Draw: break;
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

std::vector<TrayAction> TrayController::on(const TrayEvent& e) {
  if (auto* p = std::get_if<CaptureHotkey>(&e)) {
    if (p->action == HotkeyAction::SaveReplay) return {};  // not wired yet
    return capture(p->action);
  }
  if (auto* p = std::get_if<MenuCapture>(&e)) return capture(p->action);
  if (std::holds_alternative<TrayLeftClick>(e)) {
    return recorder_running_ ? stop() : capture(HotkeyAction::Region);
  }
  if (std::holds_alternative<StopHotkey>(e) || std::holds_alternative<MenuStop>(e)) return stop();
  if (std::holds_alternative<DrawHotkey>(e)) return recorder_running_ ? std::vector<TrayAction>{SendDraw{}} : std::vector<TrayAction>{};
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
  return {};
}

std::vector<TrayAction> TrayController::capture(HotkeyAction a) {
  // A screenshot is its own short-lived process, independent of any recording (it allows only one of itself).
  if (a == HotkeyAction::Screenshot) return {SpawnShot{}};
  if (a == HotkeyAction::Gif) return {SpawnGif{}};  // the same, recording a short GIF (pressed again, it stops)
  std::string mode = recorder_mode(a);
  if (recorder_running_ || mode.empty()) return {};  // while a recorder exists, other capture keys are ignored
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
  return out;
}

}  // namespace javil
