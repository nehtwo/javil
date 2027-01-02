#pragma once
// What the Settings window shows, painted the same way into its HWND and into --render-settings' WIC bitmap.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/camera_logic.h"
#include "core/capture_state.h"
#include "core/game_detect.h"
#include "core/mic_meter.h"
#include "core/panel_ctl.h"
#include "core/settings.h"
#include "core/settings_model.h"
#include "media/camera.h"
#include "settings_app/clips_view.h"
#include "settings_app/shots_view.h"
#include "ui/gfx.h"

namespace javil::panel {

// The open popup: a list at its control, or the webcam TEST preview.
enum class PopupKind { None, Resolution, App, MicDevice, Camera, CameraRes, Position, CameraTest, LastCrop, LastSize, LastSound };

inline constexpr wchar_t kDefaultMicrophone[] = L"DEFAULT MICROPHONE";  // Settings::mic_device is empty

struct View {
  Settings s;
  std::vector<int> fps_values;  // the frame rates offered
  Page page = Page::Capture;
  Layout layout;                // see relayout
  Size room{kW, kH};            // design px there is for a large clip: large_room
  std::wstring save_dir_shown;  // s.save_dir, or the default folder
  int scroll = 0;               // design px the content under the header is scrolled up
  double art_s = 0;             // how long the picture has been moving, in seconds; 0: still
  int header_line = 0;  // beside the wordmark: header_line()
  int symbol = 0;       // the close button: core/symbols.h
  int focus = kCtlPage;
  bool focus_visible = true;  // the outline shows once the keyboard is used
  CtlRef hover;
  int listening = -1;  // the key box (HotkeyAction index) waiting for keys
  uint64_t listen_ms = 0;
  std::wstring key_message;  // the last rebind's outcome; cleared when focus moves
  uint32_t keys_in_use = 0;  // capture keys (bit = HotkeyAction) another app held when the tray registered them
  bool saved_visible = false;
  bool themes_open = false;  // every theme's arch shows, not just the chosen one
  CaptureState capture;      // what the tray is doing
  std::wstring game;         // the running game's name; empty: none
  PopupKind popup = PopupKind::None;
  std::vector<std::wstring> popup_apps;    // the app picker's entries (see app_picker_entries), fixed while it is open
  bool popup_idle = true;                  // nothing but ticked programs and the window entry is playing sound
  std::vector<std::wstring> popup_ticked;  // the ticked ones; stored in Settings::app_exes when it closes
  // The open list, taken when it opened (painting never asks the devices): its rows, the current choice's row (-1:
  // none) and a last, unselectable note line (NO CAMERA FOUND).
  std::vector<std::wstring> popup_rows;
  int popup_selected = -1;
  std::wstring popup_note;
  int popup_hover = -1;
  int popup_top = 0;                            // first row shown when the list has more rows than fit
  std::wstring mic_name;                        // friendly name of s.mic_device; empty: the default
  CameraState camera_state = CameraState::Off;  // TEST / position preview
  CameraFrame camera_frame;                     // newest frame shown
  CameraMode camera_mode;                       // for the TEST line
  // INSTANT REPLAY. CUSTOM is view state: picked, or the saved length is not a preset when Settings opens; it stays
  // chosen while the slider passes 5, 10 or 20.
  bool replay_custom = false;
  GameRules replay_rules;  // library folders (added/excluded are taken from `s`)
  std::vector<std::wstring> replay_seen;
  std::vector<ReplayGameRow> replay_rows;  // the list, sorted; see rebuild_replay_rows
  int replay_sel = 0;                      // the list's selected row (keyboard focus)
  int replay_top = 0;                      // first visible row
  std::optional<uint64_t> sessions_used;   // bytes of all sessions; nothing until they were looked at
  MicTestState mic_test = MicTestState::Off;
  float mic_level = 0;  // the meter, 0..1
  ListenState listen = ListenState::Off;
  int listen_left = 0;  // ms of LISTEN's recording still to go
  ClipsView clips;
  ShotsView shots;
  ClipsShown shown;     // of both, on this page; see show_clips and show_shots
  bool fools = false;   // core/fools.h: over everything, and it takes every click
  uint64_t fools_ms = 0;  // since it opened
};

// Design px to physical px for one paint. The header strip never scrolls.
struct Metrics {
  float scale = 1.0f;
  int client_h = 0;  // physical
  int scroll = 0;    // design px the rest is scrolled up
  int S(int v) const;
  RectI fixed(RectI design) const;
  RectI at(RectI design) const;  // scrolled
  int header_bottom() const { return S(kHeaderBottom + 1); }
};

// The layout for the view's page, frame rates and keys.
void relayout(View& v);

void paint(Gfx& g, const View& v, const Metrics& m);

// The control under a client point (physical px), ignoring the popup. ctl -1: none.
CtlRef hit(const View& v, const Metrics& m, int x, int y);

// The open popup's geometry and its row under a point: -1 for none, -2 when the point is outside the popup.
Popup popup_of(const View& v);
int hit_popup(const View& v, const Metrics& m, int x, int y);

// Where the fools are (physical px); the window under them may be scrolled.
RectI fools_rect(const View& v, const Metrics& m);

// The design rect that keyboard focus outlines for a stop (a whole group of segments).
RectI focus_rect(const View& v, int ctl);
std::vector<int> stops_of(const View& v);

// The list from replay_seen and the added/excluded paths in `s`; keeps the selection and scroll in range.
void rebuild_replay_rows(View& v);
int replay_minutes_selected(const View& v);  // which of 5 / 10 / 20 / CUSTOM is chosen
void replay_select(View& v, int delta);      // moves the selection and scrolls to keep it in view
void replay_scroll(View& v, int delta);

// The microphone is open for TEST or LISTEN.
bool mic_running(const View& v);

}  // namespace javil::panel
