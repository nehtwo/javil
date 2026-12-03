#pragma once
// What the settings window shows, painted the same way into its HWND and into --render-settings' WIC bitmap.
#include <cstdint>
#include <string>
#include <vector>

#include "core/backdrop.h"
#include "core/mic_meter.h"
#include "core/settings.h"
#include "core/settings_layout.h"
#include "ui/gfx.h"

namespace javil {

// Focus (Tab) order. Each radio group is one stop; the close button takes clicks only.
enum SettingsCtl : int {
  kCtlRes,
  kCtlFps,
  kCtlQuality,
  kCtlMic,
  kCtlMicTest,
  kCtlAppSound,
  kCtlPicker,
  kCtlSysSound,
  kCtlKey0,  // + HotkeyAction index
  kCtlTheme = kCtlKey0 + kHotkeyActionCount,
  kCtlChange,
  kCtlAutostart,
  kCtlChime,
  kCtlVolume,    // shown only while the chime is on
  kCtlAdvanced,  // until pressed; then kCtlEncoder takes its place
  kCtlEncoder,
  kCtlClose,
};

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
  bool popup_open = false;
  bool encoder_popup = false;            // the open popup is the encoder list, not the app picker
  std::vector<std::wstring> popup_apps;  // apps playing sound when the picker opened
  int popup_hover = -1;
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

// The open popup's geometry (app picker or encoder list) and its row under a point: -1 for none, -2 when the point
// is outside the popup.
PopupPlacement settings_popup(const SettingsView& v);
int hit_popup(const SettingsView& v, const ViewMetrics& m, int x, int y);

// Design rect that keyboard focus highlights for a stop (the selected radio for a group).
RectI focus_rect(const SettingsView& v, int ctl);

// Focus stops in Tab order for the current settings (the volume slider only while the chime is on), ending with
// [ ADVANCED ], or the encoder drop-down once `advanced`.
std::vector<int> focus_stops(const Settings& s, bool advanced);

}  // namespace javil
