#include "settings_app/settings_window.h"

#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

#include "core/audio_mix.h"
#include "core/camera_logic.h"
#include "core/card_fold.h"
#include "core/format.h"
#include "core/ipc.h"
#include "core/mic_denoise.h"
#include "core/replay_logic.h"
#include "core/replay_watch.h"
#include "core/resolution.h"
#include "core/settings.h"
#include "core/settings_layout.h"
#include "core/settings_model.h"
#include "core/widgets_logic.h"
#include "media/audio_devices.h"
#include "media/camera.h"
#include "media/mic_model.h"
#include "settings_app/intro_window.h"
#include "settings_app/mic_test.h"
#include "settings_app/settings_view.h"
#include "tray/game_watch.h"
#include "ui/gfx.h"
#include "ui/sound_player.h"
#include "ui/widgets.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

constexpr UINT_PTR kBlinkTimer = 1;  // 500 ms repaint while a key box listens (animations on only)
constexpr UINT_PTR kSavedTimer = 2;  // one-shot: hides [ SAVED ] after 1.5 s
constexpr UINT_PTR kMeterTimer = 3;  // 33 ms while the microphone test or LISTEN runs
constexpr UINT_PTR kCameraTimer = 4;  // 33 ms while TEST or the POSITION popup is open: takes the newest frame
constexpr UINT_PTR kStepTimer = 5;   // one-shot: saves the replay length 500 ms after its last change
constexpr int kScrollStep = 20;      // design px per wheel line
// Posted by the listening hook: wParam the virtual key, lParam the MOD_* bits held with it.
constexpr UINT kMsgListenKey = WM_APP + 20;
// From the microphone test's thread: wParam the HRESULT of opening (or of a later failure), lParam the test's number.
constexpr UINT kMsgMicTest = WM_APP + 21;
// From the camera: wParam the HRESULT of opening (or of a later failure), lParam the start's number.
constexpr UINT kMsgCamera = WM_APP + 22;

struct ListenSounds {  // two .wav files; empty without a filter
  std::vector<uint8_t> before, after;
};

struct App {
  HWND hwnd = nullptr;
  Gfx gfx;
  float scale = 1.0f;
  int client_h = 0;  // physical px
  SettingsView v;
  std::wstring ini;
  uint32_t auto_opened = 0;  // cards opened for this window only (a held key to show); never saved as the user's choice
  KeyBoxState key_state;
  HHOOK listen_hook = nullptr;  // WH_KEYBOARD_LL, only while a key box listens
  int dragging = -1;  // the slider (kCtlBitrate or a kCtlSound0 + n) that has the mouse, or -1
  int drag_start_value = 0;
  bool tracking_leave = false;
  bool save_pending = false;  // a stepped value (replay minutes, bitrate, a volume) is not saved yet (kStepTimer)
  int wheel_rest = 0;
  MicTest mic;
  LPARAM mic_tag = 0;      // the running test's number; messages from an earlier one are ignored
  ULONGLONG mic_start = 0, mic_tick = 0;  // GetTickCount64 when it started, and at the last bar update
  std::future<ListenSounds> listen_job;  // LISTEN: filtering the sample, on a thread of its own
  std::shared_ptr<std::atomic<bool>> listen_cancel;  // set: listen_job hurries to its end
  std::vector<uint8_t> listen_after;  // the filtered sample, until its turn to play
  ULONGLONG listen_from = 0;          // GetTickCount64 when LISTEN's current step began
  ULONGLONG listen_ms = 0;            // how long a playback step lasts
  Camera cam;              // runs only while TEST or the POSITION popup is open
  LPARAM cam_tag = 0;      // the current start's number; messages from an earlier one are ignored
  ULONGLONG cam_start = 0;  // GetTickCount64 at the start, for TEST's time limit
  // What the open device list's rows stand for, taken when it opened: microphones (after DEFAULT MICROPHONE),
  // cameras, or capture sizes.
  std::vector<AudioDevice> list_mics;
  std::vector<CameraInfo> list_cams;
  std::vector<Size> list_sizes;
  ULONGLONG games_scanned = 0;  // GetTickCount64 at the last game scan, for the activation throttle
  bool games_refresh_pending = false;  // an activation by a click: scan once the button is up
};

App* g_app = nullptr;

ViewMetrics metrics(const App& a) { return {a.scale, a.client_h, a.v.scroll}; }
int S(const App& a, int v) { return int(std::lround(double(v) * double(a.scale))); }
void redraw(App& a) { InvalidateRect(a.hwnd, nullptr, FALSE); }
HWND find_tray() { return FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr); }

// Highest current refresh rate over the attached displays.
int max_refresh_hz() {
  int best = 0;
  DISPLAY_DEVICEW dd{};
  dd.cb = sizeof dd;
  for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i, dd.cb = sizeof dd) {
    if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsW(dd.DeviceName, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
      best = std::max(best, int(dm.dmDisplayFrequency));
  }
  return best ? best : 60;
}

void relayout(SettingsView& v) {
  v.layout = settings_layout(v.fps_values, app_choices_label(v.s.app_exes, kPickerLabelChars).size(), v.open);
}

int max_scroll(const App& a) {
  const int visible = int(double(a.client_h) / double(a.scale));
  return std::max(0, a.v.layout.height - visible);
}

void set_scroll(App& a, int s) {
  s = std::clamp(s, 0, max_scroll(a));
  if (s != a.v.scroll) {
    a.v.scroll = s;
    redraw(a);
  }
}

// Scrolls so design rect r and a focus outline round it are inside the content area; its top first.
void scroll_into_view(App& a, RectI r) {
  const int top = kSettingsTitleBottom + a.v.scroll;
  const int bottom = int(double(a.client_h) / double(a.scale)) - kSettingsBorder + a.v.scroll;
  if (r.t - kFocusMargin < top) set_scroll(a, r.t - kFocusMargin - kSettingsTitleBottom);
  else if (r.b + kFocusMargin > bottom) set_scroll(a, a.v.scroll + (r.b + kFocusMargin - bottom));
}

void scroll_to_focus(App& a) { scroll_into_view(a, focus_rect(a.v, a.v.focus)); }

// save_settings, then the tray reloads, then [ SAVED ] for 1.5 s.
void commit(App& a) {
  a.save_pending = false;  // the save below holds the pending length too
  KillTimer(a.hwnd, kStepTimer);
  if (save_settings(a.ini, a.v.s)) {
    if (HWND tray = find_tray()) PostMessageW(tray, WM_JAVIL_RELOAD, 0, 0);
    a.v.saved_visible = true;
    SetTimer(a.hwnd, kSavedTimer, 1500, nullptr);
  }
  redraw(a);
}

UINT async_mods() {
  UINT m = 0;
  if (GetAsyncKeyState(VK_CONTROL) < 0) m |= MOD_CONTROL;
  if (GetAsyncKeyState(VK_MENU) < 0) m |= MOD_ALT;
  if (GetAsyncKeyState(VK_SHIFT) < 0) m |= MOD_SHIFT;
  if (GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0) m |= MOD_WIN;
  return m;
}

// While a key box listens, takes every non-modifier key-down before RegisterHotKey sees it (so combinations held
// by the tray or other apps reach the box instead of firing), posts it to the window and eats it. Modifiers,
// key-ups and Alt+Tab pass through. It runs on this UI thread, inside the message loop, so it stays tiny.
LRESULT CALLBACK listen_hook_proc(int code, WPARAM wp, LPARAM lp) {
  App* a = g_app;
  if (code == HC_ACTION && a && a->v.listening >= 0 && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
    const UINT vk = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp)->vkCode;
    const UINT mods = async_mods();
    if (!is_modifier_vk(vk) && !(vk == VK_TAB && (mods & MOD_ALT))) {
      PostMessageW(a->hwnd, kMsgListenKey, vk, LPARAM(mods));
      return 1;
    }
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

void stop_listening(App& a) {
  if (a.listen_hook) {
    UnhookWindowsHookEx(a.listen_hook);
    a.listen_hook = nullptr;
  }
  if (a.v.listening < 0) return;
  a.v.listening = -1;
  a.key_state.phase = KeyBoxState::Idle;
  KillTimer(a.hwnd, kBlinkTimer);
  redraw(a);
}

void start_listening(App& a, int key) {
  stop_listening(a);
  a.v.listening = key;
  a.key_state.phase = KeyBoxState::Listening;
  a.v.listen_ms = 0;
  a.v.key_message.clear();
  if (animations_on()) SetTimer(a.hwnd, kBlinkTimer, 500, nullptr);  // otherwise the caret stays steady
  a.listen_hook = SetWindowsHookExW(WH_KEYBOARD_LL, listen_hook_proc, GetModuleHandleW(nullptr), 0);
  redraw(a);
}

// Capture keys the tray could not register (another app had them when it started or reloaded). 0 when javil isn't
// running or doesn't answer: nothing is shown then.
uint32_t query_keys_not_held(const Settings& s) {
  HWND tray = find_tray();
  if (!tray) return 0;
  DWORD_PTR reply = 0;
  if (!SendMessageTimeoutW(tray, WM_JAVIL_QUERY_HELD, 0, 0, SMTO_ABORTIFHUNG, 2000, &reply)) return 0;
  return keys_not_held(s.hotkeys, LRESULT(reply), s.replay);
}

// kCopyTryHotkey to the tray: nullopt when javil isn't running, 0 when the send failed or timed out.
std::optional<LRESULT> ask_tray(const App& a, int key, Hotkey h) {
  HWND tray = find_tray();
  if (!tray) return std::nullopt;
  TryHotkeyMsg m{uint32_t(key), h.mods, h.vk};
  COPYDATASTRUCT cd{kCopyTryHotkey, sizeof m, &m};
  DWORD_PTR result = 0;
  if (!SendMessageTimeoutW(tray, WM_COPYDATA, reinterpret_cast<WPARAM>(a.hwnd), reinterpret_cast<LPARAM>(&cd),
                           SMTO_ABORTIFHUNG, 2000, &result))
    return LRESULT{0};
  return LRESULT(result);
}

// SAVE REPLAY is only registered while INSTANT REPLAY is on. When another app holds its key the tray catches it with its
// keyboard listener, so turning replay on never flags the key as taken.
void probe_save_replay_key(App& a, const Settings&) {
  a.v.keys_in_use &= ~(1u << static_cast<int>(HotkeyAction::SaveReplay));
}

UINT current_mods() {
  UINT m = 0;
  if (GetKeyState(VK_CONTROL) < 0) m |= MOD_CONTROL;
  if (GetKeyState(VK_MENU) < 0) m |= MOD_ALT;
  if (GetKeyState(VK_SHIFT) < 0) m |= MOD_SHIFT;
  if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) m |= MOD_WIN;
  return m;
}

// One key-down while a key box listens.
void feed_key(App& a, UINT vk, UINT mods) {
  if (vk == VK_F4 && mods == MOD_ALT) {  // Alt+F4 still closes Settings
    stop_listening(a);
    DestroyWindow(a.hwnd);
    return;
  }
  const int key = a.v.listening;
  const KeyBoxOutcome o = on_key(a.key_state, vk, mods);
  if (o.kind == KeyBoxOutcome::None) return;
  stop_listening(a);
  if (o.kind == KeyBoxOutcome::Cancel) return;
  const Hotkey h = o.kind == KeyBoxOutcome::Clear ? Hotkey{} : o.hotkey;
  const RebindVerdict r =
      decide_rebind(a.v.s.hotkeys, HotkeyAction(key), h, [&] { return ask_tray(a, key, h); });
  a.v.key_message = r.message;
  if (r.save) {
    a.v.s.hotkeys[size_t(key)] = h;
    a.v.keys_in_use &= ~(1u << key);  // the tray holds the new key (or it is cleared, or javil isn't running)
    commit(a);
  }
  redraw(a);
}

// Rows of a device list: as wide as a list under a button can show (the card's inner width less the row insets).
constexpr size_t kListRowChars = 47;

bool same_link(const std::wstring& x, const std::wstring& y) {
  return CompareStringOrdinal(x.c_str(), int(x.size()), y.c_str(), int(y.size()), TRUE) == CSTR_EQUAL;
}

// The friendly name of microphone `id`; empty for the default or one no longer present.
std::wstring mic_name_of(const std::wstring& id) {
  if (id.empty()) return {};
  for (const AudioDevice& d : capture_devices())
    if (d.id == id) return d.name;
  return {};
}

bool camera_popup(PopupKind k) { return k == PopupKind::Position || k == PopupKind::CameraTest; }

// Opens the saved camera at the saved size for the popup just opened; frames arrive through kCameraTimer.
void start_camera(App& a) {
  a.v.camera_frame = {};  // seq 0: the new start's first frame (seq 1) is taken; no earlier image is shown
  a.v.camera_mode = {};
  a.v.camera_state = CameraState::Opening;
  a.cam_start = GetTickCount64();
  a.cam.start(a.v.s.camera_device, a.v.s.camera_w, a.v.s.camera_h, a.hwnd, kMsgCamera, ++a.cam_tag);
  SetTimer(a.hwnd, kCameraTimer, 33, nullptr);
}

// Closes the device (the light goes off) and forgets the image.
void stop_camera(App& a) {
  KillTimer(a.hwnd, kCameraTimer);
  a.cam.stop();
  a.v.camera_state = CameraState::Off;
  a.v.camera_frame = {};
  a.v.camera_mode = {};
}

// Takes the camera's state and newest frame; repaints only when either changed. A failure closes the device at once
// and leaves its message up until the popup closes; POSITION then has nothing left to poll (TEST keeps its timer for
// its time limit).
void sync_camera(App& a) {
  if (!camera_popup(a.v.popup) || a.v.camera_state == CameraState::Off) return;
  bool changed = a.cam.latest(a.v.camera_frame);
  const CameraState st = camera_state(int32_t(a.cam.status()));
  if (st != a.v.camera_state) {
    a.v.camera_state = st;
    changed = true;
    if (st == CameraState::Running) {
      a.v.camera_mode = a.cam.mode();
    } else if (st != CameraState::Opening) {
      a.cam.stop();
      if (a.v.popup == PopupKind::Position) KillTimer(a.hwnd, kCameraTimer);
    }
  }
  if (changed) redraw(a);
}

// The app picker closes: what is ticked is stored, in one save, and with nothing ticked APPLICATION SOUND is off.
void finish_app_popup(App& a) {
  if (!apply_app_choice(a.v.s, a.v.popup_ticked)) return;
  relayout(a.v);
  commit(a);
}

void close_popup(App& a) {
  if (a.v.popup == PopupKind::None) return;
  if (a.v.popup == PopupKind::App) finish_app_popup(a);
  if (camera_popup(a.v.popup)) stop_camera(a);
  a.v.popup = PopupKind::None;
  a.v.popup_rows.clear();
  a.v.popup_note.clear();
  a.v.popup_selected = -1;
  a.v.popup_hover = -1;
  a.v.popup_top = 0;
  a.v.popup_apps.clear();
  a.v.popup_ticked.clear();
  a.list_mics.clear();
  a.list_cams.clear();
  a.list_sizes.clear();
  redraw(a);
}

// Rows in the open list, its note included, and how many show: the rest scroll.
int popup_total(const SettingsView& v) { return int(v.popup_rows.size()) + (v.popup_note.empty() ? 0 : 1); }

// Brings row `row` of the open list into view.
void popup_show_row(SettingsView& v, int row) {
  v.popup_top = list_top_for(v.popup_top, row, settings_popup(v).rows, popup_total(v));
}

// The open popup and the button above it, to scroll into view together.
RectI popup_with_button(const SettingsView& v, RectI button) {
  RectI r = settings_popup(v).rect;
  r.t = std::min(r.t, button.t);
  return r;
}

// Opens a list popup with its rows taken now: the device lists are asked here, never while painting.
void open_list(App& a, PopupKind kind) {
  SettingsView& v = a.v;
  const Settings& s = v.s;
  std::vector<std::wstring> rows;
  std::wstring note;
  int sel = -1;
  a.list_mics.clear();
  a.list_cams.clear();
  a.list_sizes.clear();
  switch (kind) {
    case PopupKind::App:
      v.popup_ticked = s.app_exes;
      {
        const std::vector<std::wstring> playing = apps_playing_sound();
        v.popup_idle = playing.empty();
        v.popup_apps = app_picker_entries(playing, v.popup_ticked);  // fixed while the popup is open
      }
      rows = app_picker_rows(v.popup_apps, v.popup_ticked);
      note = app_picker_note(!v.popup_idle, false);  // a last line always: the rows never move
      break;
    case PopupKind::Encoder:
      for (int i = 0; i < kEncoderCount; ++i) rows.emplace_back(encoder_label(VideoEncoder(i)));
      sel = int(s.encoder);
      break;
    case PopupKind::MicDevice:
      a.list_mics = capture_devices();
      rows.emplace_back(kDefaultMicrophone);
      sel = s.mic_device.empty() ? 0 : -1;
      for (size_t i = 0; i < a.list_mics.size(); ++i) {
        rows.push_back(device_label(a.list_mics[i].name, kListRowChars));
        if (!s.mic_device.empty() && a.list_mics[i].id == s.mic_device) sel = int(i) + 1;
      }
      break;
    case PopupKind::Camera:
      a.list_cams = list_cameras();
      if (a.list_cams.empty()) note = camera_message(CameraState::NoDevice);
      for (size_t i = 0; i < a.list_cams.size(); ++i) {
        rows.push_back(device_label(a.list_cams[i].name, kListRowChars));
        if (s.camera_device.empty() ? i == 0 : same_link(a.list_cams[i].link, s.camera_device)) sel = int(i);
      }
      break;
    case PopupKind::CameraRes:
      // The chosen camera's sizes (camera_modes falls back to the first camera as recording does); without a camera
      // or its modes, just the saved size.
      if (!list_cameras().empty()) a.list_sizes = camera_resolutions(camera_modes(s.camera_device));
      else note = camera_message(CameraState::NoDevice);
      if (a.list_sizes.empty()) a.list_sizes.push_back({s.camera_w, s.camera_h});
      for (size_t i = 0; i < a.list_sizes.size(); ++i) {
        rows.push_back(camera_res_label(a.list_sizes[i].w, a.list_sizes[i].h));
        if (a.list_sizes[i].w == s.camera_w && a.list_sizes[i].h == s.camera_h) sel = int(i);
      }
      break;
    case PopupKind::Position:
      for (int i = 0; i < 4; ++i) rows.emplace_back(camera_corner_label(CameraCorner(i)));
      sel = int(s.camera_corner);
      break;
    case PopupKind::None:
    case PopupKind::CameraTest:
      return;
  }
  v.popup = kind;
  v.popup_rows = std::move(rows);
  v.popup_note = std::move(note);
  v.popup_selected = sel;
  v.popup_hover = v.popup_rows.empty() ? -1 : std::max(0, sel);
  v.popup_top = 0;
  popup_show_row(v, v.popup_hover);
  if (kind == PopupKind::Position) {
    scroll_into_view(a, popup_with_button(v, v.layout.camera_pos));
    start_camera(a);
  } else {
    scroll_into_view(a, settings_popup(v).rect);
  }
  redraw(a);
}

// TEST: the live preview under the button, until STOP, Esc, a click outside, focus leaving or kCameraTestSeconds.
void open_camera_test(App& a) {
  close_popup(a);
  a.v.popup = PopupKind::CameraTest;
  scroll_into_view(a, popup_with_button(a.v, a.v.layout.camera_test));
  start_camera(a);
  redraw(a);
}

void on_camera_message(App& a, LPARAM tag) {
  if (tag == a.cam_tag) sync_camera(a);
}

void camera_tick(App& a) {
  if (a.v.popup == PopupKind::CameraTest && GetTickCount64() - a.cam_start >= ULONGLONG(kCameraTestSeconds) * 1000) {
    close_popup(a);
    return;
  }
  sync_camera(a);
}

// A click or Space on a row of the app picker: tick or untick it; the popup stays open. A 9th tick is refused.
void toggle_app(App& a, int row) {
  SettingsView& v = a.v;
  if (row < 0 || size_t(row) >= v.popup_apps.size()) return;
  const AppToggle t = app_picker_toggle(v.popup_ticked, v.popup_apps[size_t(row)]);
  v.popup_ticked = t.ticked;
  v.popup_rows = app_picker_rows(v.popup_apps, v.popup_ticked);
  v.popup_note = app_picker_note(!v.popup_idle, t.refused);
  popup_show_row(v, row);
  redraw(a);
}

void pick_encoder(App& a, int row) {
  close_popup(a);
  const VideoEncoder e = VideoEncoder(std::clamp(row, 0, kEncoderCount - 1));
  if (e == a.v.s.encoder) return;
  a.v.s.encoder = e;
  commit(a);
}

void stop_mic_test(App& a, MicTestState shown);
void toggle_mic_test(App& a);
void stop_listen(App& a);

// DEFAULT MICROPHONE stores an empty id. A test running restarts on the new microphone.
void pick_mic(App& a, int row) {
  std::wstring id, name;
  if (row > 0 && size_t(row) <= a.list_mics.size()) {
    id = a.list_mics[size_t(row - 1)].id;
    name = a.list_mics[size_t(row - 1)].name;
  }
  close_popup(a);
  a.v.mic_name = name;
  if (id == a.v.s.mic_device) return;
  a.v.s.mic_device = id;
  commit(a);
  stop_listen(a);
  if (a.v.mic_test == MicTestState::Opening || a.v.mic_test == MicTestState::Running) {
    stop_mic_test(a, MicTestState::Off);
    toggle_mic_test(a);
  }
}

// The camera's link and name; the saved resolution is kept (recording picks the closest mode the camera has).
void pick_camera(App& a, int row) {
  if (row < 0 || size_t(row) >= a.list_cams.size()) return close_popup(a);
  const CameraInfo c = a.list_cams[size_t(row)];
  close_popup(a);
  if (c.link == a.v.s.camera_device && c.name == a.v.s.camera_name) return;
  a.v.s.camera_device = c.link;
  a.v.s.camera_name = c.name;
  commit(a);
}

void pick_camera_res(App& a, int row) {
  if (row < 0 || size_t(row) >= a.list_sizes.size()) return close_popup(a);
  const Size z = a.list_sizes[size_t(row)];
  close_popup(a);
  if (z.w == a.v.s.camera_w && z.h == a.v.s.camera_h) return;
  a.v.s.camera_w = z.w;
  a.v.s.camera_h = z.h;
  commit(a);
}

void pick_position(App& a, int row) {
  close_popup(a);
  const CameraCorner c = CameraCorner(std::clamp(row, 0, 3));
  if (c == a.v.s.camera_corner) return;
  a.v.s.camera_corner = c;
  commit(a);
}

// A row picked in whichever list is open; with no rows (only a note), nothing is picked.
void pick_row(App& a, int row) {
  if (a.v.popup_rows.empty()) return close_popup(a);
  switch (a.v.popup) {
    case PopupKind::App: toggle_app(a, row); break;
    case PopupKind::Encoder: pick_encoder(a, row); break;
    case PopupKind::MicDevice: pick_mic(a, row); break;
    case PopupKind::Camera: pick_camera(a, row); break;
    case PopupKind::CameraRes: pick_camera_res(a, row); break;
    case PopupKind::Position: pick_position(a, row); break;
    case PopupKind::None:
    case PopupKind::CameraTest: close_popup(a); break;
  }
}

void pick_folder(App& a) {
  ComPtr<IFileOpenDialog> dlg;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
  DWORD opts = 0;
  dlg->GetOptions(&opts);
  dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
  dlg->SetTitle(L"SAVE CLIPS TO");
  ComPtr<IShellItem> current;
  if (SUCCEEDED(SHCreateItemFromParsingName(a.v.save_dir_shown.c_str(), nullptr, IID_PPV_ARGS(&current))))
    dlg->SetFolder(current.Get());
  if (FAILED(dlg->Show(a.hwnd))) return;  // cancelled
  ComPtr<IShellItem> item;
  if (FAILED(dlg->GetResult(&item))) return;
  PWSTR path = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return;
  const std::wstring dir = path;
  CoTaskMemFree(path);
  if (dir == a.v.save_dir_shown) return;
  a.v.s.save_dir = dir;
  a.v.save_dir_shown = dir;
  commit(a);
}

// replay_seen.txt as the tray wrote it (UTF-8, CRLF); never written from here.
std::vector<std::wstring> read_seen_file() {
  std::ifstream f(replay_seen_path(), std::ios::binary);
  if (!f) return {};
  const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return parse_seen(decode_seen_text(bytes));
}

// The library folders are scanned again and replay_seen.txt is read again, so a game installed or run since Settings
// opened shows. The rows change only when the result differs; the selection and the scroll stay on their games.
void scan_games(App& a) {
  a.games_scanned = GetTickCount64();
  a.v.replay_rules = build_game_rules(a.v.s);
  a.v.replay_seen = read_seen_file();
  std::vector<ReplayGameRow> rows =
      replay_game_rows(a.v.replay_rules, a.v.replay_seen, a.v.s.replay_games, a.v.s.replay_excluded);
  if (rows == a.v.replay_rows) return;
  const ReplayListPos p =
      replay_list_after_rebuild(a.v.replay_rows, rows, {a.v.replay_sel, a.v.replay_top}, kReplayListRows);
  a.v.replay_rows = std::move(rows);
  a.v.replay_sel = p.sel;
  a.v.replay_top = p.top;
  a.v.hover = {};  // the row under the pointer may be another game now
  if (a.v.replay_rows.empty() && a.v.focus == kCtlReplayList) a.v.focus = kCtlReplayAdd;
  redraw(a);
}

// [ REFRESH ]: always scans.
void refresh_games(App& a) { scan_games(a); }

// Coming back to the window: a scan, unless one ran in the last 5 s (the one at open included). A mouse button down
// (the click that activated the window may be on the list) waits for its release, so an [ X ] cannot hit another game.
constexpr ULONGLONG kActivationScanGapMs = 5000;
void refresh_games_on_activation(App& a) {
  if (GetTickCount64() - a.games_scanned < kActivationScanGapMs) return;
  if (GetKeyState(VK_LBUTTON) < 0 || GetKeyState(VK_RBUTTON) < 0) {
    a.games_refresh_pending = true;
    return;
  }
  scan_games(a);
}

// [ ADD GAME ]: the open dialog for a program, then it joins replay_games (and leaves replay_excluded).
void add_game(App& a) {
  ComPtr<IFileOpenDialog> dlg;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
  DWORD opts = 0;
  dlg->GetOptions(&opts);
  dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
  const COMDLG_FILTERSPEC types[] = {{L"Programs (*.exe)", L"*.exe"}};
  dlg->SetFileTypes(1, types);
  dlg->SetTitle(L"ADD GAME");
  if (FAILED(dlg->Show(a.hwnd))) return;  // cancelled
  ComPtr<IShellItem> item;
  if (FAILED(dlg->GetResult(&item))) return;
  PWSTR path = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return;
  const std::wstring exe = path;
  CoTaskMemFree(path);
  add_replay_game(a.v.s, exe);
  rebuild_replay_rows(a.v);
  const std::wstring key = normalize_exe(exe);
  for (size_t i = 0; i < a.v.replay_rows.size(); ++i)
    if (normalize_exe(a.v.replay_rows[i].path) == key) {
      a.v.replay_sel = int(i);
      replay_select(a.v, 0);
    }
  commit(a);
}

// A run of steps (replay minutes, bitrate, a volume) is saved once, 500 ms after the last: each save reloads the tray,
// and the tray restarts the replay for a changed length or bitrate.
void save_soon(App& a) {
  a.save_pending = true;
  SetTimer(a.hwnd, kStepTimer, 500, nullptr);
  redraw(a);
}

// The stepper or a radio set the length; the estimate follows when painting.
void set_replay_minutes(App& a, int minutes) {
  if (minutes == a.v.s.replay_minutes) return;
  a.v.s.replay_minutes = minutes;
  save_soon(a);
}

void remove_game(App& a, int visible_row) {
  const int idx = a.v.replay_top + visible_row;
  if (idx < 0 || idx >= int(a.v.replay_rows.size())) return;
  remove_replay_game(a.v.s, a.v.replay_rows[size_t(idx)]);
  rebuild_replay_rows(a.v);
  if (a.v.replay_rows.empty() && a.v.focus == kCtlReplayList) a.v.focus = kCtlReplayAdd;
  commit(a);
}

// The slider a control stop is, with its range, and the setting it edits.
Slider slider_for(App& a, int ctl) {
  Slider sl;
  if (ctl == kCtlBitrate) {
    sl.min_value = kBitrateMinMbps;
    sl.max_value = kBitrateMaxMbps;
    sl.step = kBitrateStepMbps;
    sl.rect = metrics(a).content(a.v.layout.bitrate);
  } else {
    sl.step = 10;  // a sound's volume: 0..100
    sl.rect = metrics(a).content(a.v.layout.sound[size_t(ctl - kCtlSound0)]);
  }
  return sl;
}

bool is_sound_slider(int ctl) { return ctl >= kCtlSound0 && ctl <= kCtlSoundLast; }

int& slider_value(App& a, int ctl) {
  return ctl == kCtlBitrate ? a.v.s.bitrate_mbps : sound_slider_volume(a.v.s, ctl - kCtlSound0);
}

// A sound slider was set: play that sound at its new volume (a later one replaces it).
void preview_sound(App& a, int ctl) {
  const int i = ctl - kCtlSound0;
  play_sound_async(sound_slider_sound(i), slider_value(a, ctl));
}

// While dragging a slider: the value follows the pointer; it is saved once, on release (end_drag).
void set_slider(App& a, int ctl, int x) {
  const int value = slider_for(a, ctl).value_at(x, a.scale);
  if (value == slider_value(a, ctl)) return;
  slider_value(a, ctl) = value;
  redraw(a);
}

// The button went up or the capture was lost: commit if the value moved. Runs once per drag.
void end_drag(App& a) {
  if (a.dragging < 0) return;
  const int ctl = a.dragging;
  a.dragging = -1;
  if (GetCapture() == a.hwnd) ReleaseCapture();  // its WM_CAPTURECHANGED finds dragging already reset
  if (slider_value(a, ctl) != a.drag_start_value) {
    commit(a);
    if (is_sound_slider(ctl)) preview_sound(a, ctl);
  }
}

void stop_mic_test(App& a, MicTestState shown) {
  a.mic.stop();
  KillTimer(a.hwnd, kMeterTimer);
  a.v.mic_test = shown;
  a.v.mic_level = 0;
  redraw(a);
}

// Opens the chosen microphone with the level bar on it, keeping the first `keep_frames` frames.
void open_mic(App& a, size_t keep_frames) {
  a.v.mic_test = MicTestState::Opening;
  a.v.mic_level = 0;
  a.mic_start = a.mic_tick = GetTickCount64();
  a.mic.start(a.hwnd, kMsgMicTest, ++a.mic_tag, a.v.s.mic_device, keep_frames);
  SetTimer(a.hwnd, kMeterTimer, 33, nullptr);
  redraw(a);
}

// TEST starts the microphone test; while it opens or runs the same button (STOP) ends it.
void toggle_mic_test(App& a) {
  stop_listen(a);
  if (a.v.mic_test == MicTestState::Opening || a.v.mic_test == MicTestState::Running) {
    stop_mic_test(a, MicTestState::Off);
    return;
  }
  open_mic(a, 0);
}

void on_mic_message(App& a, HRESULT hr, LPARAM tag) {
  if (tag != a.mic_tag || a.v.mic_test == MicTestState::Off) return;
  const MicTestState s = mic_test_state(int32_t(hr));
  if (s == MicTestState::Running) {
    a.v.mic_test = s;
    if (a.v.listen == ListenState::Opening) {
      a.v.listen = ListenState::Speak;
      a.v.listen_left = kListenMs;
      a.listen_from = GetTickCount64();
    }
    redraw(a);
  } else {
    a.v.listen = ListenState::Off;
    stop_mic_test(a, s);
  }
}

// The sample as it was and filtered, on a thread of its own: loading the filter and running it takes about a second.
ListenSounds filter_sample(std::vector<float> sample, const std::atomic<bool>& cancel) {
  auto wav = [](std::vector<float>& sound) {
    std::vector<int16_t> pcm(sound.size());
    std::transform(sound.begin(), sound.end(), pcm.begin(), pcm16);
    std::fill(sound.begin(), sound.end(), 0.0f);
    std::vector<uint8_t> out = make_wav(pcm, kMixRate);
    std::fill(pcm.begin(), pcm.end(), int16_t(0));
    return out;
  };
  ListenSounds sounds;
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (const Denoiser filter = load_mic_denoiser()) {
    const Denoiser stoppable{[&](float* out, const float* in) {
                               if (!cancel) filter.block(out, in);
                             },
                             filter.delay};
    std::vector<float> clean = denoise_all(stoppable, sample);
    sounds.after = wav(clean);
    sounds.before = wav(sample);
  }
  std::fill(sample.begin(), sample.end(), 0.0f);
  if (SUCCEEDED(co)) CoUninitialize();
  return sounds;
}

void drop_listen_job(App& a) {
  if (!a.listen_job.valid()) return;
  *a.listen_cancel = true;
  ListenSounds sounds = a.listen_job.get();  // at most the time the filter takes to load
  for (std::vector<uint8_t>* s : {&sounds.before, &sounds.after}) std::fill(s->begin(), s->end(), uint8_t(0));
}

// Ends LISTEN wherever it is; the sample is gone afterwards.
void stop_listen(App& a) {
  const ListenState was = a.v.listen;
  if (was == ListenState::Off) return;
  a.v.listen = ListenState::Off;
  a.v.listen_left = 0;
  drop_listen_job(a);
  std::fill(a.listen_after.begin(), a.listen_after.end(), uint8_t(0));
  a.listen_after.clear();
  if (was == ListenState::Before || was == ListenState::After) stop_wav();
  if (listen_busy(was)) stop_mic_test(a, MicTestState::Off);  // the timer too
  redraw(a);
}

// LISTEN records the microphone the way TEST opens it, then plays the sample as it was and filtered.
void toggle_listen(App& a) {
  if (listen_busy(a.v.listen)) return stop_listen(a);
  if (a.v.mic_test != MicTestState::Off) stop_mic_test(a, MicTestState::Off);
  open_mic(a, size_t(kListenMs) * kMixRate / 1000);
  a.v.listen = ListenState::Opening;
}

void play_step(App& a, ListenState step, std::vector<uint8_t> wav) {
  constexpr ULONGLONG kPauseMs = 300;
  a.v.listen = step;
  a.listen_from = GetTickCount64();
  a.listen_ms = wav.size() / 4 * 1000 / kMixRate + kPauseMs;  // 4 bytes a frame
  play_wav_async(std::move(wav));
  redraw(a);
}

// The sample is complete: the microphone closes before anything plays, so it never hears the playback.
void filter_heard(App& a) {
  std::vector<float> sample = a.mic.take_sample();
  stop_mic_test(a, MicTestState::Off);
  a.v.listen_left = 0;
  a.v.listen = sample.empty() ? ListenState::Off : ListenState::Working;
  redraw(a);
  if (sample.empty()) return;
  a.listen_cancel = std::make_shared<std::atomic<bool>>(false);
  a.listen_job = std::async(std::launch::async, [sample = std::move(sample), cancel = a.listen_cancel]() mutable {
    return filter_sample(std::move(sample), *cancel);
  });
  SetTimer(a.hwnd, kMeterTimer, 33, nullptr);
}

void play_heard(App& a) {
  ListenSounds sounds = a.listen_job.get();
  if (sounds.before.empty()) {
    KillTimer(a.hwnd, kMeterTimer);
    a.v.listen = ListenState::NoFilter;
    return redraw(a);
  }
  a.listen_after = std::move(sounds.after);
  play_step(a, ListenState::Before, std::move(sounds.before));
}

// One tick of LISTEN. True when there is no level bar to move.
bool listen_tick(App& a, ULONGLONG now) {
  const ULONGLONG gone = now - a.listen_from;
  if (a.v.listen == ListenState::Speak) {
    if (gone >= ULONGLONG(kListenMs)) {
      filter_heard(a);
      return true;
    }
    const std::wstring shown = listen_status(a.v.listen, a.v.listen_left);
    a.v.listen_left = kListenMs - int(gone);
    if (listen_status(a.v.listen, a.v.listen_left) != shown) redraw(a);
    return false;
  }
  if (a.v.listen == ListenState::Working) {
    if (a.listen_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) play_heard(a);
    return true;
  }
  if (a.v.listen != ListenState::Before && a.v.listen != ListenState::After) return false;
  if (gone < a.listen_ms) return true;
  if (a.v.listen == ListenState::Before)
    play_step(a, ListenState::After, std::exchange(a.listen_after, {}));
  else
    stop_listen(a);
  return true;
}

void meter_tick(App& a) {
  const ULONGLONG now = GetTickCount64();
  if (listen_tick(a, now)) return;
  if (now - a.mic_start >= ULONGLONG(kMicTestSeconds) * 1000) {
    if (listen_busy(a.v.listen)) return stop_listen(a);  // the microphone never opened
    stop_mic_test(a, MicTestState::Off);
    return;
  }
  const float dt = float(now - a.mic_tick) / 1000.0f;
  a.mic_tick = now;
  const float level = meter_fall(a.v.mic_level, meter_position(a.mic.take_peak()), dt);
  if (level != a.v.mic_level) {
    a.v.mic_level = level;
    redraw(a);
  }
}

SIZE window_size(const App& a, const RECT& work);
RECT work_area_of(HMONITOR mon);

// Resizes the window to the content height now laid out (as far as the work area allows), keeping its top-left; it
// moves up only as far as needed to stay on screen.
void fit_window_height(App& a) {
  RECT wr{};
  GetWindowRect(a.hwnd, &wr);
  const RECT work = work_area_of(MonitorFromWindow(a.hwnd, MONITOR_DEFAULTTONEAREST));
  const SIZE sz = window_size(a, work);
  const int top = std::max<int>(work.top, std::min<int>(wr.top, work.bottom - sz.cy));
  SetWindowPos(a.hwnd, nullptr, wr.left, top, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
  set_scroll(a, a.v.scroll);  // the new height may leave less to scroll
}

// The legend was clicked, or Enter / Space on it. Folding takes down what the card's controls had open (a popup, a
// microphone test, a key box listening); focus inside it moves to the legend. The state is remembered in the ini
// without the reload message, so the tray never restarts anything for it.
void toggle_card(App& a, int card) {
  const bool folding = (a.v.open & card_bit(card)) != 0;
  if (folding) {
    close_popup(a);
    if (card == kCardAudio) stop_listen(a);
    if (card == kCardAudio && (a.v.mic_test == MicTestState::Opening || a.v.mic_test == MicTestState::Running))
      stop_mic_test(a, MicTestState::Off);
    if (card == kCardKeybinds) {
      stop_listening(a);
      a.v.key_message.clear();
    }
  }
  a.auto_opened &= ~card_bit(card);  // from now on the card's state is the user's
  const int legend_y = a.v.layout.cards[size_t(card)].legend.t - a.v.scroll;  // where the legend is on screen
  a.v.open ^= card_bit(card);
  a.v.hover = {};
  relayout(a.v);
  if (folding && ctl_card(a.v.focus) == card) a.v.focus = fold_ctl(card);
  fit_window_height(a);
  set_scroll(a, a.v.layout.cards[size_t(card)].legend.t - legend_y);  // keep the legend where it was, as far as the content allows
  scroll_into_view(a, a.v.layout.cards[size_t(card)].legend);
  save_open_cards(a.ini, a.v.open & ~a.auto_opened);
  redraw(a);
}

// A click or Space/Enter on a control. x is the pointer's x for the slider, or -1 from the keyboard.
void activate(App& a, CtlRef t, int x) {
  Settings& s = a.v.s;
  if (const int card = fold_card(t.ctl); card >= 0) {
    toggle_card(a, card);
    return;
  }
  if (t.ctl >= kCtlKey0 && t.ctl < kCtlKey0 + kHotkeyActionCount) {
    if (a.v.listening != t.ctl - kCtlKey0) start_listening(a, t.ctl - kCtlKey0);
    return;
  }
  switch (t.ctl) {
    case kCtlRes:
      if (s.resolution == resolution_at(t.sub)) return;
      s.resolution = resolution_at(t.sub);
      break;
    case kCtlFps:
      if (s.fps == a.v.fps_values[size_t(t.sub)]) return;
      s.fps = a.v.fps_values[size_t(t.sub)];
      break;
    case kCtlTheme:
      if (s.theme == ThemeId(t.sub)) return;
      s.theme = ThemeId(t.sub);
      break;
    case kCtlCameraAspect:
      if (s.camera_aspect == CameraAspect(t.sub)) return;
      s.camera_aspect = CameraAspect(t.sub);
      break;
    case kCtlCameraSize:
      if (s.camera_size == CameraSize(t.sub)) return;
      s.camera_size = CameraSize(t.sub);
      break;
    case kCtlDrawing: s.drawing = !s.drawing; break;
    case kCtlReplay:
      s.replay = !s.replay;
      if (s.replay) probe_save_replay_key(a, s);
      break;
    case kCtlReplayMic: s.replay_mic = !s.replay_mic; break;
    case kCtlReplayCamera: s.replay_camera = !s.replay_camera; break;
    case kCtlReplayMode:
      if (t.sub < 0 || t.sub > 2 || int(s.replay_mode) == t.sub) return;
      s.replay_mode = ReplayMode(t.sub);
      break;
    case kCtlReplayRefresh: refresh_games(a); return;
    case kCtlReplayMinutes:
      if (t.sub < 3) {
        a.v.replay_custom = false;
        set_replay_minutes(a, kReplayPresets[t.sub]);
        redraw(a);
      } else if (!a.v.replay_custom) {  // CUSTOM starts at the current length
        a.v.replay_custom = true;
        set_replay_minutes(a, replay_custom_start(s.replay_minutes));
        redraw(a);
      }
      return;
    case kCtlReplayMinus:
    case kCtlReplayPlus:
      set_replay_minutes(a, replay_step(clamp_replay_minutes(s.replay_minutes), t.ctl == kCtlReplayPlus ? 1 : -1));
      return;
    case kCtlReplayAdd: add_game(a); return;
    case kCtlReplayList:
      if (x >= 0) {  // a click: pick the row
        a.v.replay_sel = std::clamp(a.v.replay_top + t.sub, 0, std::max(0, int(a.v.replay_rows.size()) - 1));
        redraw(a);
      } else {  // Delete: [ X ] on the selected row
        remove_game(a, a.v.replay_sel - a.v.replay_top);
      }
      return;
    case kCtlReplayRemove: remove_game(a, t.sub); return;
    case kCtlMic: s.mic = !s.mic; break;
    case kCtlMicTest: toggle_mic_test(a); return;
    case kCtlNoise: s.noise_suppression = !s.noise_suppression; break;
    case kCtlListen: toggle_listen(a); return;
    case kCtlMicDevice: open_list(a, PopupKind::MicDevice); return;
    case kCtlCamera: s.camera = !s.camera; break;
    case kCtlCameraDevice: open_list(a, PopupKind::Camera); return;
    case kCtlCameraRes: open_list(a, PopupKind::CameraRes); return;
    case kCtlCameraTest: open_camera_test(a); return;  // while it is open, STOP is a click outside it
    case kCtlCameraPos: open_list(a, PopupKind::Position); return;
    case kCtlCameraOnScreen: s.camera_on_screen = !s.camera_on_screen; break;
    case kCtlAppSound: set_app_sound(s, !s.app_sound); break;
    case kCtlSysSound: set_system_sound(s, !s.system_sound); break;
    case kCtlSeparateTracks: s.separate_tracks = !s.separate_tracks; break;
    case kCtlAutostart: s.start_with_windows = !s.start_with_windows; break;
    case kCtlSkipIntro: s.skip_intro = !s.skip_intro; break;
    case kCtlPicker: open_list(a, PopupKind::App); return;
    case kCtlAdvanced:  // the encoder row takes its place, focused
      a.v.advanced = true;
      a.v.focus = kCtlEncoder;
      a.v.hover = {};
      redraw(a);
      return;
    case kCtlEncoder: open_list(a, PopupKind::Encoder); return;
    case kCtlChange: pick_folder(a); return;
    case kCtlBitrate:
    case kCtlSound0:
    case kCtlSound0 + 1:
    case kCtlSound0 + 2:
    case kCtlSound0 + 3:
    case kCtlSoundLast:
      if (x >= 0) {
        a.dragging = t.ctl;
        a.drag_start_value = slider_value(a, t.ctl);
        SetCapture(a.hwnd);
        set_slider(a, t.ctl, x);
      }
      return;
    case kCtlClose: DestroyWindow(a.hwnd); return;
    default: return;
  }
  commit(a);
}

// The key message belongs to the key box that has focus, so it goes when focus moves elsewhere.
void set_focus(App& a, int ctl) {
  if (ctl == a.v.focus) return;
  a.v.focus = ctl;
  a.v.key_message.clear();
}

void move_focus(App& a, bool back) {
  const std::vector<int> stops = focus_stops(a.v);
  auto it = std::find(stops.begin(), stops.end(), a.v.focus);
  const int cur = it == stops.end() ? 0 : int(it - stops.begin());
  set_focus(a, stops[size_t(focus_next(cur, int(stops.size()), back))]);
  scroll_to_focus(a);
  redraw(a);
}

// Arrow keys: Left/Right move within a radio group or change a slider; Up/Down move focus on a slider and elsewhere.
void arrow(App& a, int delta, bool vertical) {
  Settings& s = a.v.s;
  if (is_sound_slider(a.v.focus)) {  // Left/Right step the volume and play it; Up/Down move on
    if (vertical) {
      move_focus(a, delta < 0);
    } else {
      int& vol = slider_value(a, a.v.focus);
      const int value = slider_step(vol, delta, 0, 100, 10);
      if (value != vol) {
        vol = value;
        save_soon(a);
        preview_sound(a, a.v.focus);
      }
    }
    scroll_to_focus(a);
    return;
  }
  switch (a.v.focus) {
    case kCtlRes: activate(a, {kCtlRes, radio_move(resolution_index(s.resolution), kResolutionCount, delta)}, -1); break;
    case kCtlFps: {
      auto it = std::find(a.v.fps_values.begin(), a.v.fps_values.end(), s.fps);
      const int cur = it == a.v.fps_values.end() ? 0 : int(it - a.v.fps_values.begin());
      activate(a, {kCtlFps, radio_move(cur, int(a.v.fps_values.size()), delta)}, -1);
      break;
    }
    case kCtlBitrate: {
      if (vertical) {
        move_focus(a, delta < 0);
        break;
      }
      const int value = slider_step(s.bitrate_mbps, delta, kBitrateMinMbps, kBitrateMaxMbps, kBitrateStepMbps);
      if (value != s.bitrate_mbps) {
        s.bitrate_mbps = value;
        save_soon(a);
      }
      break;
    }
    case kCtlTheme: activate(a, {kCtlTheme, radio_move(int(s.theme), 5, delta)}, -1); break;
    case kCtlCameraAspect:
      activate(a, {kCtlCameraAspect, radio_move(int(s.camera_aspect), 3, delta)}, -1);
      break;
    case kCtlCameraSize: activate(a, {kCtlCameraSize, radio_move(int(s.camera_size), 3, delta)}, -1); break;
    case kCtlReplayMinutes:
      activate(a, {kCtlReplayMinutes, radio_move(replay_minutes_selected(a.v), 4, delta)}, -1);
      break;
    case kCtlReplayMode:
      activate(a, {kCtlReplayMode, radio_move(int(s.replay_mode), 3, delta)}, -1);
      break;
    case kCtlReplayMinus:
    case kCtlReplayPlus:
      if (vertical) move_focus(a, delta < 0);
      else activate(a, {delta < 0 ? kCtlReplayMinus : kCtlReplayPlus, 0}, -1);
      break;
    case kCtlReplayList:
      if (vertical) {
        replay_select(a.v, delta);
        redraw(a);
      }
      break;
    default:
      if (vertical) move_focus(a, delta < 0);
  }
  scroll_to_focus(a);
}

void on_keydown(App& a, UINT vk) {
  if (a.v.popup != PopupKind::None) {
    // Every row is reachable (the list scrolls); a list of just a note has none.
    const int rows = int(a.v.popup_rows.size());
    if (vk == VK_UP || vk == VK_DOWN) {
      if (rows > 0) {
        a.v.popup_hover = radio_move(std::max(a.v.popup_hover, 0), rows, vk == VK_UP ? -1 : 1);
        popup_show_row(a.v, a.v.popup_hover);
        redraw(a);
      }
    } else if (vk == VK_SPACE || (vk == VK_RETURN && a.v.popup != PopupKind::App)) {
      if (rows > 0) pick_row(a, std::clamp(a.v.popup_hover, 0, rows - 1));
      else close_popup(a);
    } else if (vk == VK_RETURN) {  // the app picker stays open for ticking: Enter is how it is closed
      close_popup(a);
    } else if (vk == VK_ESCAPE || vk == VK_TAB) {
      close_popup(a);
    }
    return;
  }
  switch (vk) {
    case VK_ESCAPE: DestroyWindow(a.hwnd); break;
    case VK_TAB: move_focus(a, GetKeyState(VK_SHIFT) < 0); break;
    case VK_SPACE:
    case VK_RETURN:
      if (a.v.focus != kCtlRes && a.v.focus != kCtlFps && a.v.focus != kCtlBitrate && a.v.focus != kCtlTheme &&
          a.v.focus != kCtlCameraAspect && a.v.focus != kCtlCameraSize && !is_sound_slider(a.v.focus) &&
          a.v.focus != kCtlReplayMinutes && a.v.focus != kCtlReplayMode && a.v.focus != kCtlReplayList)
        activate(a, {a.v.focus, 0}, -1);
      break;
    case VK_DELETE:
      if (a.v.focus == kCtlReplayList) activate(a, {kCtlReplayList, 0}, -1);
      break;
    case VK_OEM_MINUS:
    case VK_SUBTRACT:
    case VK_OEM_PLUS:
    case VK_ADD:
      if (a.v.focus == kCtlReplayMinus || a.v.focus == kCtlReplayPlus)
        activate(a, {vk == VK_OEM_MINUS || vk == VK_SUBTRACT ? kCtlReplayMinus : kCtlReplayPlus, 0}, -1);
      break;
    case VK_LEFT: arrow(a, -1, false); break;
    case VK_RIGHT: arrow(a, 1, false); break;
    case VK_UP: arrow(a, -1, true); break;
    case VK_DOWN: arrow(a, 1, true); break;
  }
}

void on_lbuttondown(App& a, int x, int y) {
  const ViewMetrics m = metrics(a);
  if (a.v.popup != PopupKind::None) {
    const int row = hit_popup(a.v, m, x, y);
    if (row >= 0) pick_row(a, row);
    else if (row == -2) close_popup(a);  // a click outside closes it and does nothing else
    return;
  }
  const CtlRef t = hit_settings(a.v, m, x, y);
  if (a.v.listening >= 0 && t.ctl != kCtlKey0 + a.v.listening) stop_listening(a);
  if (t.ctl < 0) return;
  if (t.ctl != kCtlClose) {
    if (t.ctl == kCtlReplayRemove) {  // [ X ] is no focus stop: the list takes focus, on that row
      a.v.replay_sel = a.v.replay_top + t.sub;
      set_focus(a, kCtlReplayList);
    } else {
      set_focus(a, t.ctl);
    }
    redraw(a);
  }
  activate(a, t, x);
}

void on_mousemove(App& a, int x, int y) {
  if (!a.tracking_leave) {
    TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, a.hwnd, 0};
    a.tracking_leave = TrackMouseEvent(&tme) != FALSE;
  }
  if (a.dragging >= 0) {
    set_slider(a, a.dragging, x);
    return;
  }
  const ViewMetrics m = metrics(a);
  if (a.v.popup != PopupKind::None) {
    const int row = hit_popup(a.v, m, x, y);
    if (row >= 0 && row != a.v.popup_hover) {
      a.v.popup_hover = row;
      redraw(a);
    }
    return;
  }
  const CtlRef t = hit_settings(a.v, m, x, y);
  if (!(t == a.v.hover)) {
    a.v.hover = t;
    redraw(a);
  }
}

// Client-area point under a design rect?
bool over(const App& a, RectI design, int x, int y) {
  const RectI r = metrics(a).content(design);
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

void on_wheel(App& a, int delta, int x, int y) {
  const SettingsLayout& l = a.v.layout;
  if (a.v.popup != PopupKind::None) {  // an open list takes the wheel: it scrolls its rows, or nothing
    a.wheel_rest += delta;
    const int notches = a.wheel_rest / WHEEL_DELTA;
    a.wheel_rest -= notches * WHEEL_DELTA;
    const int total = popup_total(a.v), visible = settings_popup(a.v).rows;
    const int top = list_clamp_top(a.v.popup_top - notches, visible, total);
    if (a.v.popup != PopupKind::CameraTest && notches && top != a.v.popup_top) {
      a.v.popup_top = top;
      redraw(a);
    }
    return;
  }
  const bool stepper = a.v.replay_custom && over(a, {l.replay_step_minus.l, l.replay_step_minus.t,
                                                     l.replay_step_plus.r, l.replay_step_plus.b}, x, y);
  const bool list = a.v.s.replay_mode != ReplayMode::Desktop && int(a.v.replay_rows.size()) > kReplayListRows && over(a, l.replay_list, x, y);
  if (stepper || list) {
    a.wheel_rest += delta;
    const int notches = a.wheel_rest / WHEEL_DELTA;
    a.wheel_rest -= notches * WHEEL_DELTA;
    if (notches && stepper)
      set_replay_minutes(a, replay_step(clamp_replay_minutes(a.v.s.replay_minutes), notches));
    else if (notches) {
      replay_scroll(a.v, -notches);
      redraw(a);
    }
    return;
  }
  UINT lines = 3;
  SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
  if (lines == WHEEL_PAGESCROLL) lines = 10;
  a.wheel_rest += delta;
  const int notches = a.wheel_rest / WHEEL_DELTA;
  a.wheel_rest -= notches * WHEEL_DELTA;
  if (notches) set_scroll(a, a.v.scroll - notches * int(lines) * kScrollStep);
}

// Window size for the current scale on the work area `work`: fixed width, as tall as the open cards need and fits
// (the rest scrolls).
SIZE window_size(const App& a, const RECT& work) {
  return {S(a, kSettingsW), std::min<LONG>(S(a, a.v.layout.height), work.bottom - work.top)};
}

RECT work_area_of(HMONITOR mon) {
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(mon, &mi);
  return mi.rcWork;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  App* ap = g_app;
  if (!ap || !ap->hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
  App& a = *ap;
  switch (msg) {
    case WM_NCHITTEST: {
      const LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);
      if (hit != HTCLIENT) return hit;
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &pt);
      if (pt.y < metrics(a).title_bottom() && hit_settings(a.v, metrics(a), pt.x, pt.y).ctl != kCtlClose)
        return HTCAPTION;
      return HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:
      if (wp == HTCAPTION) return 0;  // fixed size: no maximise
      break;
    case WM_SYSCOMMAND:
      if ((wp & 0xFFF0) == SC_KEYMENU || (wp & 0xFFF0) == SC_MAXIMIZE) return 0;  // no menu, fixed size
      break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      if (a.v.listening >= 0) {
        // Keys come from the hook (kMsgListenKey); only if it couldn't be installed are they read here.
        // Alt combinations arrive as WM_SYSKEYDOWN and never reach DefWindowProc while listening.
        if (!a.listen_hook) feed_key(a, UINT(wp), current_mods());
        return 0;
      }
      if (msg == WM_SYSKEYDOWN) {
        if (wp == VK_F4) {
          DestroyWindow(hwnd);
          return 0;
        }
        break;
      }
      on_keydown(a, UINT(wp));
      return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
      if (a.v.listening >= 0) {
        // Without the hook, PrintScreen often arrives only as a key-up.
        if (!a.listen_hook && wp == VK_SNAPSHOT) feed_key(a, VK_SNAPSHOT, current_mods());
        return 0;
      }
      break;
    case kMsgListenKey:
      if (a.v.listening >= 0) feed_key(a, UINT(wp), UINT(lp));
      return 0;
    case kMsgMicTest:
      on_mic_message(a, HRESULT(int32_t(wp)), lp);
      return 0;
    case kMsgCamera:  // the state itself is read from the camera
      on_camera_message(a, lp);
      return 0;
    case WM_LBUTTONDOWN:
      on_lbuttondown(a, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
      end_drag(a);
      if (a.games_refresh_pending && GetKeyState(VK_LBUTTON) >= 0 && GetKeyState(VK_RBUTTON) >= 0) {
        a.games_refresh_pending = false;
        refresh_games_on_activation(a);
      }
      return 0;
    case WM_MOUSEMOVE:
      on_mousemove(a, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_MOUSELEAVE:
      a.tracking_leave = false;
      if (a.v.hover.ctl >= 0) {
        a.v.hover = {};
        redraw(a);
      }
      return 0;
    case WM_MOUSEWHEEL: {
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &pt);
      on_wheel(a, GET_WHEEL_DELTA_WPARAM(wp), pt.x, pt.y);
      return 0;
    }
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE) {
        stop_listening(a);
        close_popup(a);
      } else {
        refresh_games_on_activation(a);  // a library scan, about 7 ms here; throttled
      }
      break;  // DefWindowProc gives the window keyboard focus on activation
    case WM_TIMER:
      if (wp == kBlinkTimer) {
        a.v.listen_ms += 500;
        redraw(a);
      } else if (wp == kMeterTimer) {
        meter_tick(a);
      } else if (wp == kCameraTimer) {
        camera_tick(a);
      } else if (wp == kStepTimer) {
        KillTimer(hwnd, kStepTimer);
        if (a.save_pending) commit(a);
      } else if (wp == kSavedTimer) {
        KillTimer(hwnd, kSavedTimer);
        a.v.saved_visible = false;
        redraw(a);
      }
      return 0;
    case WM_SIZE:
      a.client_h = HIWORD(lp);
      a.gfx.resize(LOWORD(lp), HIWORD(lp));
      set_scroll(a, a.v.scroll);
      redraw(a);
      return 0;
    case WM_DPICHANGED: {
      a.scale = float(HIWORD(wp)) / 96.0f;
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      const SIZE sz = window_size(a, work_area_of(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST)));
      SetWindowPos(hwnd, nullptr, r->left, r->top, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
      a.gfx.set_scale(a.scale);
      set_scroll(a, a.v.scroll);
      redraw(a);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd, &ps);
      a.gfx.begin();
      paint_settings(a.gfx, a.v, metrics(a));
      const HRESULT hr = a.gfx.end();
      EndPaint(hwnd, &ps);
      if (hr == D2DERR_RECREATE_TARGET) redraw(a);
      return 0;
    }
    case WM_DESTROY:
      if (a.save_pending) {  // flush the last length step; commit() would repaint a dying window
        a.save_pending = false;
        if (save_settings(a.ini, a.v.s))
          if (HWND tray = find_tray()) PostMessageW(tray, WM_JAVIL_RELOAD, 0, 0);
      }
      KillTimer(hwnd, kStepTimer);
      stop_listening(a);
      a.mic.stop();
      if (listen_busy(a.v.listen)) stop_wav();
      drop_listen_job(a);
      a.cam.stop();
      KillTimer(hwnd, kMeterTimer);
      KillTimer(hwnd, kCameraTimer);
      KillTimer(hwnd, kSavedTimer);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

int run_window(App& a) {
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                           GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
  wc.hIconSm = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  wc.lpszClassName = kSettingsClass;
  if (!RegisterClassExW(&wc)) return 1;

  a.ini = settings_path();
  a.v.s = load_settings(a.ini);
  a.v.fps_values = fps_radio_values(fps_choices(max_refresh_hz()), a.v.s.fps);
  a.v.save_dir_shown = a.v.s.save_dir.empty() ? default_save_dir() : a.v.s.save_dir;
  a.v.advanced = a.v.s.encoder != VideoEncoder::Gpu;
  // Asked once, at open: later rebinds tell their own outcome, and a reload posted after a commit would race it.
  a.v.keys_in_use = query_keys_not_held(a.v.s);
  a.v.mic_name = mic_name_of(a.v.s.mic_device);  // once: painting never asks the devices
  // INSTANT REPLAY: CUSTOM unless the saved length is a preset; the seen games are read once (the tray owns the file).
  a.v.replay_custom = !is_replay_preset(a.v.s.replay_minutes);
  a.v.replay_rules = build_game_rules(a.v.s);
  a.v.replay_seen = read_seen_file();
  rebuild_replay_rows(a.v);
  a.games_scanned = GetTickCount64();  // the first activation, just after the window shows, does not scan again
  a.v.open = load_open_cards(a.ini);
  if (a.v.keys_in_use) {  // the note about taken keys must be seen, but this is not the user's choice
    a.auto_opened = card_bit(kCardKeybinds) & ~a.v.open;
    a.v.open |= a.auto_opened;
  }
  relayout(a.v);
  {
    const std::vector<int> stops = focus_stops(a.v);
    if (std::find(stops.begin(), stops.end(), a.v.focus) == stops.end()) a.v.focus = stops.front();
  }

  // Created hidden on the cursor's monitor so GetDpiForWindow gives that monitor's scale, then sized and centred.
  POINT cursor{};
  GetCursorPos(&cursor);
  const RECT work = work_area_of(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY));
  HWND hwnd = CreateWindowExW(0, kSettingsClass, L"JAVIL SETTINGS", WS_POPUP | WS_MINIMIZEBOX, work.left, work.top, 1,
                              1, nullptr, nullptr, inst, nullptr);
  if (!hwnd) return 1;
  a.hwnd = hwnd;
  a.scale = float(GetDpiForWindow(hwnd)) / 96.0f;
  const SIZE sz = window_size(a, work);
  SetWindowPos(hwnd, nullptr, work.left + (work.right - work.left - sz.cx) / 2,
               work.top + (work.bottom - work.top - sz.cy) / 2, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
  if (!a.gfx.init_hwnd(hwnd)) {
    DestroyWindow(hwnd);
    return 1;
  }
  a.gfx.set_scale(a.scale);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}

}  // namespace

int run_settings(bool intro) {
  if (HWND existing = FindWindowW(kSettingsClass, nullptr)) {  // only one settings window
    SetForegroundWindow(existing);
    return 0;
  }
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  if (intro && run_intro() == IntroResult::Quit) {
    CoUninitialize();
    return 0;
  }
  int rc = 1;
  {
    App app;  // its Gfx and COM objects are released here, before CoUninitialize
    g_app = &app;
    rc = run_window(app);
    g_app = nullptr;
  }
  CoUninitialize();
  return rc;
}

bool render_settings_png(const std::wstring& path, ThemeId theme, float scale) {
  SettingsView v;
  v.s = default_settings();
  v.s.theme = theme;
  v.fps_values = {24, 30, 60, 120};
  v.save_dir_shown = default_save_dir();
  v.open = kAllCardsOpen;  // the whole window
  relayout(v);
  const SettingsLayout& l = v.layout;
  if (l.saved.b + 12 > l.height - kSettingsBorder) return false;  // content overflowed the window
  const int w = int(std::lround(kSettingsW * double(scale))), h = int(std::lround(l.height * double(scale)));
  Gfx g;
  if (!g.init_wic(UINT(w), UINT(h))) return false;
  g.set_scale(scale);
  g.set_aliased_text(true);
  g.begin();
  paint_settings(g, v, {scale, h, 0});
  if (FAILED(g.end())) return false;
  return g.save_png(path);
}

}  // namespace javil
