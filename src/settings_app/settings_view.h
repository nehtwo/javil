#pragma once
// What the settings window shows, painted the same way into its HWND and into --render-settings' WIC bitmap.
#include <cstdint>
#include <string>
#include <vector>

#include "core/backdrop.h"
#include "core/camera_logic.h"
#include "core/game_detect.h"
#include "core/mic_meter.h"
#include "core/settings.h"
#include "core/settings_layout.h"
#include "media/camera.h"
#include "ui/gfx.h"

namespace javil {

// Focus (Tab) order. Each radio group is one stop; the close button takes clicks only.
enum SettingsCtl : int {
  kCtlFoldRecording,  // a card's legend: the fold toggle, first in its card's tab order
  kCtlRes,
  kCtlFps,
  kCtlBitrate,
  kCtlDrawing,
  kCtlFoldAudio,
  kCtlMic,
  kCtlMicTest,
  kCtlMicDevice,
  kCtlAppSound,
  kCtlPicker,
  kCtlSysSound,
  kCtlFoldCamera,
  kCtlCamera,
  kCtlCameraDevice,
  kCtlCameraRes,
  kCtlCameraTest,
  kCtlCameraAspect,
  kCtlCameraSize,
  kCtlCameraPos,
  kCtlCameraOnScreen,
  kCtlFoldReplay,
  kCtlReplay,         // INSTANT REPLAY checkbox
  kCtlReplayMinutes,  // the 5 / 10 / 20 / CUSTOM radios
  kCtlReplayMinus,    // the CUSTOM stepper, shown only for CUSTOM
  kCtlReplayPlus,
  kCtlReplayMic,
  kCtlReplayCamera,
  kCtlReplayRefresh,
  kCtlReplayAdd,
  kCtlReplayList,    // the game list: one stop, Up/Down pick a row
  kCtlReplayRemove,  // a row's [ X ] (sub = visible row); takes clicks only, never focus
  kCtlFoldKeybinds,
  kCtlKey0,  // + HotkeyAction index
  kCtlFoldGeneral = kCtlKey0 + kHotkeyActionCount,
  kCtlTheme,
  kCtlChange,
  kCtlAutostart,
  kCtlSkipIntro,
  kCtlFoldSounds,
  kCtlSound0,  // + slider index: RECORD START, RECORD STOP, REPLAY SAVED, SCREENSHOT, GIF
  kCtlSoundLast = kCtlSound0 + kSoundSliderCount - 1,
  kCtlAdvanced,  // until pressed; then kCtlEncoder takes its place
  kCtlEncoder,
  kCtlClose,
};

// The card a control stop belongs to (SettingsCardId), or -1 for the rows under the cards and the close button. The
// legends count as their card's. fold_ctl is a card's legend stop; fold_card the card of a legend stop, else -1.
int ctl_card(int ctl);
int fold_ctl(int card);
int fold_card(int ctl);

// The microphone drop-down's first row and its label while mic_device is empty (or no longer present).
inline constexpr wchar_t kDefaultMicrophone[] = L"DEFAULT MICROPHONE";

// The open popup: a list under its drop-down (the encoder's opens upward), or the camera TEST preview.
enum class PopupKind { None, App, Encoder, MicDevice, Camera, CameraRes, Position, CameraTest };

// A control, and the radio within its group.
struct CtlRef {
  int ctl = -1;
  int sub = 0;
  bool operator==(const CtlRef&) const = default;
};

struct SettingsView {
  Settings s;
  std::vector<int> fps_values;  // the frame-rate radios
  SettingsLayout layout;
  std::wstring save_dir_shown;  // s.save_dir, or the default folder
  uint32_t open = kDefaultOpenCards;  // the open cards (card_bit); the others show only their legend
  int focus = kCtlRes;
  CtlRef hover;
  int listening = -1;  // the key box (HotkeyAction index) waiting for keys
  uint64_t listen_ms = 0;
  std::wstring key_message;  // the last rebind's outcome; cleared when focus moves
  uint32_t keys_in_use = 0;  // capture keys (bit = HotkeyAction) another app held when the tray registered them
  bool saved_visible = false;
  // The encoder row is shown instead of [ ADVANCED ]: once that is pressed, and from the start when the encoder
  // isn't the default, so a changed setting is never hidden.
  bool advanced = false;
  PopupKind popup = PopupKind::None;
  std::vector<std::wstring> popup_apps;  // apps playing sound when the picker opened
  // The open list, taken when it opened (painting never asks the devices): its rows, the current choice's row (-1:
  // none) and a last, unselectable note line (NO CAMERA FOUND).
  std::vector<std::wstring> popup_rows;
  int popup_selected = -1;
  std::wstring popup_note;
  int popup_hover = -1;
  std::wstring mic_name;  // friendly name of s.mic_device, looked up when Settings opens and on a pick; empty: default
  CameraState camera_state = CameraState::Off;  // TEST / position preview
  CameraFrame camera_frame;                     // newest frame shown
  CameraMode camera_mode;                       // for the TEST line
  // INSTANT REPLAY. CUSTOM is view state: picked, or the saved length is not a preset when Settings opens; it stays
  // selected while the stepper lands on 5, 10 or 20.
  bool replay_custom = false;
  GameRules replay_rules;          // library folders (added/excluded are taken from `s`)
  std::vector<std::wstring> replay_seen;
  std::vector<ReplayGameRow> replay_rows;  // the list, sorted; see rebuild_replay_rows
  int replay_sel = 0;                      // the list's selected row (keyboard focus)
  int replay_top = 0;                      // first visible row
  int scroll = 0;  // design px the content is scrolled up; the title strip and border stay put
  MicTestState mic_test = MicTestState::Off;
  float mic_level = 0;  // the level bar, 0..1
};

// Design px to physical px for one paint.
struct ViewMetrics {
  float scale = 1.0f;
  int client_h = 0;  // physical
  int scroll = 0;    // design px
  int S(int v) const;
  RectI fixed(RectI design) const;    // not scrolled: the title strip
  RectI content(RectI design) const;  // scrolled with the content
  int title_bottom() const { return S(kSettingsTitleBottom); }
  int content_bottom() const { return client_h - S(kSettingsBorder); }
};

// The woodcut tone map embedded in javil.exe (res/backdrop.bin), read once; nullptr if it is missing.
const ToneMap* backdrop_art();

void paint_settings(Gfx& g, const SettingsView& v, const ViewMetrics& m);

// The control under a client point (physical px), ignoring the popup. ctl -1: none.
CtlRef hit_settings(const SettingsView& v, const ViewMetrics& m, int x, int y);

// The open list popup's geometry and its row under a point: -1 for none, -2 when the point
// is outside the popup.
PopupPlacement settings_popup(const SettingsView& v);
int hit_popup(const SettingsView& v, const ViewMetrics& m, int x, int y);

// Design rect that keyboard focus highlights for a stop (the selected radio for a group).
RectI focus_rect(const SettingsView& v, int ctl);

// Focus stops in Tab order for the current settings: each card's legend, then its controls unless it is folded (the
// stepper only for CUSTOM, the list only when it has rows), ending with [ ADVANCED ], or the encoder drop-down once
// `advanced`.
std::vector<int> focus_stops(const SettingsView& v);

// The list from replay_seen and the added/excluded paths in `s`; keeps the selection and scroll in range.
void rebuild_replay_rows(SettingsView& v);
// Which of 5 / 10 / 20 / CUSTOM is selected.
int replay_minutes_selected(const SettingsView& v);
// The disk estimate text for the current settings.
std::wstring replay_estimate_text(const SettingsView& v);
// Moves the list's selection by `delta` and scrolls to keep it in view.
void replay_select(SettingsView& v, int delta);
// Scrolls the list by `delta` rows.
void replay_scroll(SettingsView& v, int delta);

}  // namespace javil
