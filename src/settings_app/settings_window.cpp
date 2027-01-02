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
#include <random>
#include <thread>
#include <utility>

#include "core/art_motion.h"
#include "core/audio_mix.h"
#include "core/camera_logic.h"
#include "core/capture_state.h"
#include "core/fools.h"
#include "core/format.h"
#include "core/gabriel.h"
#include "core/ipc.h"
#include "core/mic_denoise.h"
#include "core/panel_ctl.h"
#include "core/panel_layout.h"
#include "core/replay_logic.h"
#include "core/replay_watch.h"
#include "core/resolution.h"
#include "core/settings.h"
#include "core/symbols.h"
#include "core/settings_model.h"
#include "core/session_files.h"
#include "core/widgets_logic.h"
#include "media/audio_devices.h"
#include "media/camera.h"
#include "media/mic_model.h"
#include "settings_app/clips_pane.h"
#include "settings_app/shots_pane.h"
#include "settings_app/intro_window.h"
#include "settings_app/mic_test.h"
#include "settings_app/panel_view.h"
#include "tray/game_watch.h"
#include "ui/gfx.h"
#include "ui/panel_widgets.h"
#include "ui/sound_player.h"
#include "ui/widgets.h"
#include "ui/window_sight.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

using namespace panel;

constexpr UINT_PTR kBlinkTimer = 1;  // 500 ms repaint while a key box listens (animations on only)
constexpr UINT_PTR kSavedTimer = 2;  // one-shot: hides SETTINGS SAVED after 1.5 s
constexpr UINT_PTR kMeterTimer = 3;  // 33 ms while the microphone test or LISTEN runs
constexpr UINT_PTR kCameraTimer = 4;  // 33 ms while TEST or the POSITION popup is open: takes the newest frame
constexpr UINT_PTR kStepTimer = 5;   // one-shot: saves the replay length 500 ms after its last change
constexpr UINT_PTR kGameTimer = 6;   // looks for a running game every kGameLookMs
constexpr UINT_PTR kSightTimer = 7;  // once a second: what the tray does, and may the picture move?
constexpr UINT_PTR kArtTimer = 8;    // ArtMotion::kFrameMs, while it does
constexpr UINT_PTR kFoolsTimer = 9;  // one-shot: brings the fools
constexpr UINT_PTR kLaughTimer = 10;  // 15 ms while they are open (animations on only)
constexpr UINT_PTR kSessionsTimer = 11;  // looks at how much space the sessions use, while their page shows
constexpr UINT kGameLookMs = 3000, kSessionsLookMs = 5000;
constexpr int kScrollStep = 20;      // design px per wheel line
// Posted by the listening hook: wParam the virtual key, lParam the MOD_* bits held with it.
constexpr UINT kMsgListenKey = WM_APP + 20;
// From the microphone test's thread: wParam the HRESULT of opening (or of a later failure), lParam the test's number.
constexpr UINT kMsgMicTest = WM_APP + 21;
// From the camera: wParam the HRESULT of opening (or of a later failure), lParam the start's number.
constexpr UINT kMsgCamera = WM_APP + 22;
// From look_at_sessions' thread: wParam the bytes all sessions use.
constexpr UINT kMsgSessions = WM_APP + 23;

struct ListenSounds {  // two .wav files; empty without a filter
  std::vector<uint8_t> before, after;
};

struct App {
  HWND hwnd = nullptr;
  Gfx gfx;
  float scale = 1.0f;
  int client_h = 0;  // physical px
  View v;
  std::wstring ini;
  KeyBoxState key_state;
  HHOOK listen_hook = nullptr;  // WH_KEYBOARD_LL, only while a key box listens
  int dragging = -1;  // the slider (see is_slider) that has the mouse, or -1
  int drag_start_value = 0;
  bool tracking_leave = false;
  bool save_pending = false;  // a stepped value is not saved yet (kStepTimer)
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
  // What the devices offer: read when a list opens or a stepper's arrow is first used, and kept until the window is next
  // activated. `sizes` are the chosen camera's.
  std::optional<std::vector<AudioDevice>> mics;
  std::optional<std::vector<CameraInfo>> cams;
  std::optional<std::vector<Size>> sizes;
  ULONGLONG games_scanned = 0;  // GetTickCount64 at the last game scan, for the activation throttle
  bool sessions_looking = false;       // look_at_sessions' thread is at it
  bool games_refresh_pending = false;  // an activation by a click: scan once the button is up
  bool art_seen = false;  // Windows' animations are on and the picture is not hidden behind other windows
  bool art_moving = false;
  ULONGLONG art_tick = 0;  // GetTickCount64 at the last frame
  FoolsClicks logo;
  ULONGLONG fools_start = 0;  // GetTickCount64 when they came
  bool record_down = false;  // the mouse went down on RECORD
  bool hidden_to_record = false;  // minimised by RECORD, until the recording starts
  POINT small_at{};    // where the window was before a clip filled the monitor
  RECT large_at{};     // and where it is meanwhile; empty: it does not
  bool refit = false;  // its size changed while it was minimised
  ClipsPane clips{v};
  ShotsPane shots{v};
};

App* g_app = nullptr;

Metrics metrics(const App& a) { return {a.scale, a.client_h, a.v.scroll}; }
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

int max_scroll(const App& a) {
  const int visible = int(double(a.client_h) / double(a.scale));
  return std::max(0, a.v.layout.size.h - visible);
}

void set_scroll(App& a, int s) {
  s = std::clamp(s, 0, max_scroll(a));
  if (s != a.v.scroll) {
    a.v.scroll = s;
    redraw(a);
  }
}

// Scrolls so design rect r and a focus outline round it are inside the content area; its top first. The header strip
// never scrolls.
void scroll_into_view(App& a, RectI r) {
  if (r.t < kHeaderBottom) return;
  const int top = kHeaderBottom + 1 + a.v.scroll;
  const int bottom = int(double(a.client_h) / double(a.scale)) + a.v.scroll;
  if (r.t - kFocusMargin < top) set_scroll(a, r.t - kFocusMargin - kHeaderBottom - 1);
  else if (r.b + kFocusMargin > bottom) set_scroll(a, a.v.scroll + (r.b + kFocusMargin - bottom));
}

void scroll_to_focus(App& a) { scroll_into_view(a, focus_rect(a.v, a.v.focus)); }

// save_settings, then the tray reloads, then SETTINGS SAVED for 1.5 s.
void commit(App& a) {
  a.save_pending = false;  // the save below holds the pending step too
  KillTimer(a.hwnd, kStepTimer);
  if (save_settings(a.ini, a.v.s)) {
    if (HWND tray = find_tray()) PostMessageW(tray, WM_JAVIL_RELOAD, 0, 0);
    a.v.saved_visible = true;
    SetTimer(a.hwnd, kSavedTimer, 1500, nullptr);
  }
  relayout(a.v);  // a key's box is as wide as its text
  redraw(a);
}

// Opens the theme picker, or closes it to the chosen theme's arch.
void show_themes(App& a, bool open) {
  if (a.v.themes_open == open) return;
  a.v.themes_open = open;
  relayout(a.v);  // the tabs make room
  a.v.hover = {};  // what it pointed at may be gone; the next mouse move says
  redraw(a);
}

// The running game's title: the one instant replay follows, else one that has a window open.
void look_for_game(App& a) {
  DWORD_PTR tracked = 0;
  if (HWND tray = find_tray())
    if (!SendMessageTimeoutW(tray, WM_JAVIL_QUERY_GAME, 0, 0, SMTO_ABORTIFHUNG, 200, &tracked)) tracked = 0;
  GameRules rules = a.v.replay_rules;
  rules.added = a.v.s.replay_games;
  rules.excluded = a.v.s.replay_excluded;
  std::wstring game = find_playing_game(rules, uint32_t(tracked));
  if (game == a.v.game) return;
  a.v.game = std::move(game);
  redraw(a);
}

// What the tray is doing, for the line and the buttons on the picture.
void ask_state(App& a) {
  CaptureState now;
  DWORD_PTR reply = 0;
  if (HWND tray = find_tray(); tray && SendMessageTimeoutW(tray, WM_JAVIL_QUERY_STATE, 0, 0, SMTO_ABORTIFHUNG, 200, &reply))
    now = unpack_state(LRESULT(reply));
  if (now == a.v.capture) return;
  a.v.capture = now;
  redraw(a);
}

bool tell_tray(const App& a, uint32_t command) {
  HWND tray = find_tray();
  if (!tray) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(tray, &pid);
  AllowSetForegroundWindow(pid);  // it passes this on to the region picker
  COPYDATASTRUCT cd{kCopyCommand, sizeof command, &command};
  DWORD_PTR done = 0;
  return SendMessageTimeoutW(tray, WM_COPYDATA, reinterpret_cast<WPARAM>(a.hwnd), reinterpret_cast<LPARAM>(&cd), SMTO_ABORTIFHUNG, 2000,
                             &done) && done;
}

// RECORD puts this window out of the recording first. STOP leaves it where it is.
void toggle_record(App& a) {
  ask_state(a);
  const RecordButton b = record_button(a.v.capture);
  if (b == RecordButton::Stop) tell_tray(a, kCommandStop);
  if (b == RecordButton::Record && tell_tray(a, kCommandRecord)) {
    a.hidden_to_record = true;
    a.v.hover = {};
    ShowWindow(a.hwnd, SW_MINIMIZE);
  }
  ask_state(a);
}

void save_replay(App& a) {
  ask_state(a);
  if (can_save_replay(a.v.capture)) tell_tray(a, kCommandSaveReplay);
  ask_state(a);
}

// Once a second. A region picker that was closed without recording brings the window back.
void look_at_tray(App& a) {
  const bool shown = !IsIconic(a.hwnd);
  if (shown) a.hidden_to_record = false;
  if (shown || a.hidden_to_record) ask_state(a);
  if (!a.hidden_to_record || (a.v.capture.busy && !a.v.capture.recording)) return;
  a.hidden_to_record = false;
  if (a.v.capture.known && !a.v.capture.recording) ShowWindow(a.hwnd, SW_RESTORE);
}

// The picture moves while it can be seen: on the pages that show it, and not behind an open clip.
bool art_wanted(const App& a) {
  return a.art_seen && !IsIconic(a.hwnd) && (a.v.page == Page::Capture || a.v.page == Page::ReplayKeys) && !a.v.shown.open &&
         !a.v.fools;
}

void look_at_picture(App& a) {
  if (IsIconic(a.hwnd)) return;
  a.art_seen = animations_on() && !behind_windows(a.hwnd, metrics(a).at(a.v.layout.screen));
  if (a.art_seen && !a.art_moving && art_wanted(a)) redraw(a);  // painting starts it
}

void start_art(App& a) {
  if (a.art_moving || !art_wanted(a)) return;
  a.art_moving = true;
  a.art_tick = GetTickCount64();
  SetTimer(a.hwnd, kArtTimer, ArtMotion::kFrameMs, nullptr);
}

// Its clock runs only while it moves, so it goes on from where it stopped.
void art_tick(App& a) {
  if (!art_wanted(a)) {
    KillTimer(a.hwnd, kArtTimer);
    a.art_moving = false;
    return;
  }
  const ULONGLONG now = GetTickCount64();
  a.v.art_s += double(std::min<ULONGLONG>(now - a.art_tick, 2 * ArtMotion::kFrameMs)) / 1000.0;
  a.art_tick = now;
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

// The longest device name a list shows.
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
  redraw(a);
}

// Rows in the open list, its note included, and how many show: the rest scroll.
int popup_total(const View& v) { return int(v.popup_rows.size()) + (v.popup_note.empty() ? 0 : 1); }

// Brings row `row` of the open list into view.
void popup_show_row(View& v, int row) {
  v.popup_top = list_top_for(v.popup_top, row, popup_of(v).rows, popup_total(v));
}

// The open popup and the button above it, to scroll into view together.
RectI popup_with_button(const View& v, RectI button) {
  RectI r = popup_of(v).rect;
  r.t = std::min(r.t, button.t);
  return r;
}

// The devices a list or a stepper needs; read again only when `fresh`. Never called while painting.
void read_devices(App& a, PopupKind kind, bool fresh) {
  if (kind == PopupKind::MicDevice && (fresh || !a.mics)) a.mics = capture_devices();
  if (kind == PopupKind::Camera && (fresh || !a.cams)) a.cams = list_cameras();
  if (kind == PopupKind::CameraRes && (fresh || !a.sizes)) {
    // The chosen camera's sizes; camera_modes falls back to the first camera, as recording does.
    if (fresh || !a.cams) a.cams = list_cameras();
    a.sizes.emplace();
    if (!a.cams->empty()) a.sizes = camera_resolutions(camera_modes(a.v.s.camera_device));
  }
}

// What a stepper steps through and its list shows: how many choices, and which one is set (-1: none of them).
int choice_count(const App& a, PopupKind kind) {
  switch (kind) {
    case PopupKind::Resolution: return kResolutionCount;
    case PopupKind::MicDevice: return int(a.mics->size()) + 1;  // after DEFAULT MICROPHONE
    case PopupKind::Camera: return int(a.cams->size());
    case PopupKind::CameraRes: return int(a.sizes->size());
    case PopupKind::Position: return 4;
    case PopupKind::LastCrop: return int(crop_names().size());
    case PopupKind::LastSize: return int(size_names().size());
    default: return 0;
  }
}
int choice_set(const App& a, PopupKind kind) {
  const Settings& s = a.v.s;
  switch (kind) {
    case PopupKind::Resolution: return resolution_index(s.resolution);
    case PopupKind::MicDevice:
      if (s.mic_device.empty()) return 0;
      for (size_t i = 0; i < a.mics->size(); ++i)
        if ((*a.mics)[i].id == s.mic_device) return int(i) + 1;
      return -1;
    case PopupKind::Camera:
      if (s.camera_device.empty()) return a.cams->empty() ? -1 : 0;
      for (size_t i = 0; i < a.cams->size(); ++i)
        if (same_link((*a.cams)[i].link, s.camera_device)) return int(i);
      return -1;
    case PopupKind::CameraRes:
      for (size_t i = 0; i < a.sizes->size(); ++i)
        if ((*a.sizes)[i].w == s.camera_w && (*a.sizes)[i].h == s.camera_h) return int(i);
      return -1;
    case PopupKind::Position: return int(s.camera_corner);
    case PopupKind::LastCrop: return int(a.v.clips.open.edits.shape);
    case PopupKind::LastSize: return int(a.v.clips.open.edits.size);
    default: return -1;
  }
}

// Opens a list popup with its rows taken now.
void open_list(App& a, PopupKind kind) {
  View& v = a.v;
  std::vector<std::wstring> rows;
  std::wstring note;
  read_devices(a, kind, true);
  int sel = choice_set(a, kind);
  switch (kind) {
    case PopupKind::Resolution:
      for (int i = 0; i < kResolutionCount; ++i) rows.push_back(resolution_text(resolution_at(i)));
      break;
    case PopupKind::App: {
      v.popup_ticked = v.s.app_exes;
      const std::vector<std::wstring> playing = apps_playing_sound();
      v.popup_idle = playing.empty();
      v.popup_apps = app_picker_entries(playing, v.popup_ticked);  // fixed while the popup is open
      rows = app_picker_rows(v.popup_apps, v.popup_ticked);
      note = app_picker_note(!v.popup_idle, false);  // a last line always: the rows never move
      break;
    }
    case PopupKind::MicDevice:
      rows.emplace_back(kDefaultMicrophone);
      for (const AudioDevice& d : *a.mics) rows.push_back(device_label(d.name, kListRowChars));
      break;
    case PopupKind::Camera:
      if (a.cams->empty()) note = camera_message(CameraState::NoDevice);
      for (const CameraInfo& c : *a.cams) rows.push_back(device_label(c.name, kListRowChars));
      break;
    case PopupKind::CameraRes:
      if (a.cams->empty()) note = camera_message(CameraState::NoDevice);
      for (const Size& z : *a.sizes) rows.push_back(camera_res_label(z.w, z.h));
      if (rows.empty()) {  // no camera, or it does not say: just the saved size
        rows.push_back(camera_res_label(v.s.camera_w, v.s.camera_h));
        sel = 0;
      }
      break;
    case PopupKind::Position:
      for (int i = 0; i < 4; ++i) rows.emplace_back(camera_corner_label(CameraCorner(i)));
      break;
    case PopupKind::LastCrop: rows = crop_names(); break;
    case PopupKind::LastSize:
      rows = size_names();
      if (!share_fits(v.clips.open)) note = L"TOO LONG FOR 20 MB";
      break;
    case PopupKind::LastSound:
      rows = sound_rows(v.clips.open);
      if (rows.empty()) return;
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
    scroll_into_view(a, popup_with_button(v, v.layout.camera_pos.all));
    start_camera(a);
  } else {
    scroll_into_view(a, popup_of(v).rect);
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
  View& v = a.v;
  if (row < 0 || size_t(row) >= v.popup_apps.size()) return;
  const AppToggle t = app_picker_toggle(v.popup_ticked, v.popup_apps[size_t(row)]);
  v.popup_ticked = t.ticked;
  v.popup_rows = app_picker_rows(v.popup_apps, v.popup_ticked);
  v.popup_note = app_picker_note(!v.popup_idle, t.refused);
  popup_show_row(v, row);
  redraw(a);
}

// How a choice is stored: a row picked from a list at once (commit), a stepper's when the steps stop (save_soon).
using SaveFn = void (*)(App&);
void save_soon(App& a);

void pick_resolution(App& a, int row, SaveFn save) {
  close_popup(a);
  const ResolutionCap c = resolution_at(std::clamp(row, 0, kResolutionCount - 1));
  if (c == a.v.s.resolution) return;
  a.v.s.resolution = c;
  save(a);
}

void stop_mic_test(App& a, MicTestState shown);
void toggle_mic_test(App& a);
void stop_listen(App& a);

// DEFAULT MICROPHONE stores an empty id. A test running restarts on the new microphone.
void pick_mic(App& a, int row, SaveFn save) {
  std::wstring id, name;
  if (row > 0 && size_t(row) <= a.mics->size()) {
    id = (*a.mics)[size_t(row - 1)].id;
    name = (*a.mics)[size_t(row - 1)].name;
  }
  close_popup(a);
  a.v.mic_name = name;
  if (id == a.v.s.mic_device) return;
  a.v.s.mic_device = id;
  save(a);
  stop_listen(a);
  if (a.v.mic_test == MicTestState::Opening || a.v.mic_test == MicTestState::Running) {
    stop_mic_test(a, MicTestState::Off);
    toggle_mic_test(a);
  }
}

// The camera's link and name; the saved resolution is kept (recording picks the closest mode the camera has).
void pick_camera(App& a, int row, SaveFn save) {
  if (row < 0 || size_t(row) >= a.cams->size()) return close_popup(a);
  const CameraInfo c = (*a.cams)[size_t(row)];
  close_popup(a);
  if (c.link == a.v.s.camera_device && c.name == a.v.s.camera_name) return;
  a.v.s.camera_device = c.link;
  a.v.s.camera_name = c.name;
  a.sizes.reset();
  save(a);
}

void pick_camera_res(App& a, int row, SaveFn save) {
  if (row < 0 || size_t(row) >= a.sizes->size()) return close_popup(a);
  const Size z = (*a.sizes)[size_t(row)];
  close_popup(a);
  if (z.w == a.v.s.camera_w && z.h == a.v.s.camera_h) return;
  a.v.s.camera_w = z.w;
  a.v.s.camera_h = z.h;
  save(a);
}

void pick_position(App& a, int row, SaveFn save) {
  close_popup(a);
  const CameraCorner c = CameraCorner(std::clamp(row, 0, 3));
  if (c == a.v.s.camera_corner) return;
  a.v.s.camera_corner = c;
  save(a);
}

// A row of a list or a stepper's next choice.
void choose(App& a, PopupKind kind, int row, SaveFn save) {
  switch (kind) {
    case PopupKind::Resolution: pick_resolution(a, row, save); break;
    case PopupKind::App: toggle_app(a, row); break;
    case PopupKind::MicDevice: pick_mic(a, row, save); break;
    case PopupKind::Camera: pick_camera(a, row, save); break;
    case PopupKind::CameraRes: pick_camera_res(a, row, save); break;
    case PopupKind::Position: pick_position(a, row, save); break;
    case PopupKind::LastCrop:
      close_popup(a);
      a.clips.pick_shape(CropShape(row));
      break;
    case PopupKind::LastSize:
      close_popup(a);
      a.clips.pick_size(SaveSize(row));
      break;
    case PopupKind::LastSound:  // it stays open for ticking
      a.clips.toggle_track(row);
      a.v.popup_rows = sound_rows(a.v.clips.open);
      break;
    case PopupKind::None:
    case PopupKind::CameraTest: close_popup(a); break;
  }
}

// A row picked in whichever list is open; with no rows (only a note), nothing is picked.
void pick_row(App& a, int row) {
  if (a.v.popup_rows.empty()) return close_popup(a);
  choose(a, a.v.popup, row, commit);
}

// The list a stepper opens; None for any other control.
PopupKind list_of(int ctl) {
  switch (ctl) {
    case kCtlRes: return PopupKind::Resolution;
    case kCtlMicDevice: return PopupKind::MicDevice;
    case kCtlCameraDevice: return PopupKind::Camera;
    case kCtlCameraRes: return PopupKind::CameraRes;
    case kCtlCameraPos: return PopupKind::Position;
    case kCtlLastCrop: return PopupKind::LastCrop;
    case kCtlLastSize: return PopupKind::LastSize;
    default: return PopupKind::None;
  }
}

// A stepper's arrow, or Left / Right on it. With nothing to step through, its list says why.
void step_choice(App& a, PopupKind kind, int delta) {
  if (kind == PopupKind::LastCrop) return a.clips.step_shape(delta);
  if (kind == PopupKind::LastSize) return a.clips.step_size(delta);
  read_devices(a, kind, false);
  const int n = choice_count(a, kind);
  if (n == 0) return open_list(a, kind);
  choose(a, kind, step_to(choice_set(a, kind), n, delta), save_soon);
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
  a.clips.set_dir(dir);
  a.shots.set_dir(dir);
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
      replay_list_after_rebuild(a.v.replay_rows, rows, {a.v.replay_sel, a.v.replay_top}, kReplayRows);
  a.v.replay_rows = std::move(rows);
  a.v.replay_sel = p.sel;
  a.v.replay_top = p.top;
  a.v.hover = {};  // the row under the pointer may be another game now
  if (a.v.replay_rows.empty() && a.v.focus == kCtlReplayList) a.v.focus = kCtlReplayAdd;
  redraw(a);
}

// REFRESH: always scans.
void refresh_games(App& a) { scan_games(a); }

// Coming back to the window: a scan, unless one ran in the last 5 s (the one at open included). A mouse button down
// (the click that activated the window may be on the list) waits for its release, so an X cannot hit another game.
constexpr ULONGLONG kActivationScanGapMs = 5000;
void refresh_games_on_activation(App& a) {
  if (GetTickCount64() - a.games_scanned < kActivationScanGapMs) return;
  if (GetKeyState(VK_LBUTTON) < 0 || GetKeyState(VK_RBUTTON) < 0) {
    a.games_refresh_pending = true;
    return;
  }
  scan_games(a);
}

// ADD GAME: the open dialog for a program, then it joins replay_games (and leaves replay_excluded).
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

// A run of steps (a slider by key or wheel, a stepper) is saved once, 500 ms after the last: each save reloads the
// tray, and the tray restarts the replay for a changed length, bitrate, resolution or device.
void save_soon(App& a) {
  a.save_pending = true;
  SetTimer(a.hwnd, kStepTimer, 500, nullptr);
  redraw(a);
}

// The slider or a segment set the length; its size on disk follows when painting.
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

bool is_sound_slider(int ctl) { return ctl >= kCtlSound0 && ctl <= kCtlSoundLast; }
bool is_slider(int ctl) { return ctl == kCtlBitrate || ctl == kCtlReplaySlider || ctl == kCtlSessionsGb || is_sound_slider(ctl); }

// A slider's place (physical px) and range.
struct SliderRange {
  RectI rect;
  int lo = 0, hi = 100, step = 10;  // a sound's volume
};
SliderRange slider_range(const App& a, int ctl) {
  const Layout& l = a.v.layout;
  const Metrics m = metrics(a);
  if (ctl == kCtlBitrate) return {m.at(l.bitrate), kBitrateMinMbps, kBitrateMaxMbps, kBitrateStepMbps};
  if (ctl == kCtlReplaySlider) return {m.at(l.replay_slider), kReplayMinMinutes, kReplayMaxMinutes, 1};
  if (ctl == kCtlSessionsGb) return {m.at(l.sessions_slider), kSessionsMinGb, kSessionsMaxGb, kSessionsStepGb};
  return {m.at(l.sound[size_t(ctl - kCtlSound0)])};
}

int slider_value(const App& a, int ctl) {
  if (ctl == kCtlBitrate) return a.v.s.bitrate_mbps;
  if (ctl == kCtlReplaySlider) return clamp_replay_minutes(a.v.s.replay_minutes);
  if (ctl == kCtlSessionsGb) return a.v.s.sessions_gb;
  return sound_volume_for(a.v.s, sound_slider_sound(ctl - kCtlSound0));
}

void set_slider_value(App& a, int ctl, int value) {
  if (ctl == kCtlBitrate) {
    a.v.s.bitrate_mbps = value;
  } else if (ctl == kCtlReplaySlider) {
    a.v.s.replay_minutes = value;
    a.v.replay_custom = true;  // stays chosen while the slider passes 5, 10 and 20
  } else if (ctl == kCtlSessionsGb) {
    a.v.s.sessions_gb = value;
  } else {
    sound_slider_volume(a.v.s, ctl - kCtlSound0) = value;
  }
}

// A sound slider was set: play that sound at its new volume (a later one replaces it).
void preview_sound(App& a, int ctl) { play_sound_async(sound_slider_sound(ctl - kCtlSound0), slider_value(a, ctl)); }

// While dragging a slider: the value follows the pointer; it is saved once, on release (end_drag).
void set_slider(App& a, int ctl, int x) {
  const SliderRange r = slider_range(a, ctl);
  const int value = slider_value_at(r.rect, x, r.lo, r.hi, r.step, a.scale);
  if (value == slider_value(a, ctl)) return;
  set_slider_value(a, ctl, value);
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

// Shows a page: what the other one had open or running stops, and focus goes to the page tabs.
// How much space the sessions use, asked on a thread of its own: a folder on a sleeping drive takes its time.
void look_at_sessions(App& a) {
  if (a.v.page != Page::ReplayKeys || IsIconic(a.hwnd) || a.sessions_looking) return;
  a.sessions_looking = true;
  std::thread([hwnd = a.hwnd, root = sessions_root(a.v.save_dir_shown)] { PostMessageW(hwnd, kMsgSessions, WPARAM(sessions_bytes(root)), 0); }).detach();
}

void show_page(App& a, Page page) {
  show_themes(a, false);
  close_popup(a);
  stop_listening(a);
  stop_listen(a);
  if (a.v.mic_test != MicTestState::Off) stop_mic_test(a, MicTestState::Off);
  a.clips.leave();
  a.shots.leave();
  a.v.key_message.clear();
  a.v.page = page;
  a.v.focus = kCtlPage;
  a.v.hover = {};
  a.v.scroll = 0;
  a.clips.changed();
  a.shots.changed();
  a.shots.look();
  look_at_sessions(a);
}

// The user's choice of page: remembered in the ini, without the reload message, so the tray restarts nothing for it.
void set_page(App& a, Page page) {
  if ((page == a.v.page && !a.v.shown.open && !a.v.shown.shot) || !a.clips.may_leave(L"page " + std::to_wstring(int(page)))) return;
  show_page(a, page);
  save_page(a.ini, page);
}

// A click or Space/Enter on a control. x is the pointer's x for the slider, or -1 from the keyboard.
void activate(App& a, CtlRef t, int x, int y = -1) {
  Settings& s = a.v.s;
  if (const PopupKind kind = list_of(t.ctl); kind != PopupKind::None) {
    if (t.sub == kStepName) open_list(a, kind);
    else step_choice(a, kind, t.sub == kStepNext ? 1 : -1);
    return;
  }
  if (t.ctl == kCtlLastSound) return open_list(a, PopupKind::LastSound);
  if (t.ctl >= kCtlRecent && t.ctl <= kCtlClipLast) return a.clips.press(t, x, y);
  if (t.ctl >= kCtlShotGroup && t.ctl <= kCtlShotLast && t.ctl != kCtlKeepCopied) return a.shots.press(t, x >= 0);
  if (is_slider(t.ctl)) {
    if (x < 0) return;
    a.dragging = t.ctl;
    a.drag_start_value = slider_value(a, t.ctl);
    SetCapture(a.hwnd);
    set_slider(a, t.ctl, x);
    return;
  }
  if (t.ctl >= kCtlKey0 && t.ctl < kCtlKey0 + kHotkeyActionCount) {
    if (a.v.listening != t.ctl - kCtlKey0) start_listening(a, t.ctl - kCtlKey0);
    return;
  }
  switch (t.ctl) {
    case kCtlPage: set_page(a, Page(t.sub)); return;
    case kCtlLastClip: a.clips.open_last(); return;
    case kCtlSaveReplay: save_replay(a); return;
    case kCtlRecord:
      if (x < 0) return toggle_record(a);
      a.record_down = true;  // it acts when the button goes up, so that no window gets half a click
      SetCapture(a.hwnd);
      return;
    case kCtlFps:
      if (s.fps == a.v.fps_values[size_t(t.sub)]) return;
      s.fps = a.v.fps_values[size_t(t.sub)];
      break;
    case kCtlTheme:
      if (t.sub == kThemeToggle) {
        show_themes(a, !a.v.themes_open);
        return;
      }
      if (x >= 0) show_themes(a, false);  // a click picks one; the arrow keys may go on
      if (s.theme == theme_in_order(t.sub)) return;
      s.theme = theme_in_order(t.sub);
      break;
    case kCtlEncoder:
      if (s.encoder == VideoEncoder(t.sub)) return;
      s.encoder = VideoEncoder(t.sub);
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
    case kCtlSessions: s.sessions = !s.sessions; break;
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
    case kCtlReplayAdd: add_game(a); return;
    case kCtlReplayList:
      if (x >= 0) {  // a click: pick the row
        a.v.replay_sel = std::clamp(a.v.replay_top + t.sub, 0, std::max(0, int(a.v.replay_rows.size()) - 1));
        redraw(a);
      } else {  // Delete: X on the selected row
        remove_game(a, a.v.replay_sel - a.v.replay_top);
      }
      return;
    case kCtlReplayRemove: remove_game(a, t.sub); return;
    case kCtlMic: s.mic = !s.mic; break;
    case kCtlMicTest: toggle_mic_test(a); return;
    case kCtlNoise: s.noise_suppression = !s.noise_suppression; break;
    case kCtlListen: toggle_listen(a); return;
    case kCtlCamera: s.camera = !s.camera; break;
    case kCtlCameraTest: open_camera_test(a); return;  // while it is open, STOP is a click outside it
    case kCtlCameraOnScreen: s.camera_on_screen = !s.camera_on_screen; break;
    case kCtlAppSound: set_app_sound(s, !s.app_sound); break;
    case kCtlSysSound: set_system_sound(s, !s.system_sound); break;
    case kCtlSeparateTracks: s.separate_tracks = !s.separate_tracks; break;
    case kCtlAutostart: s.start_with_windows = !s.start_with_windows; break;
    case kCtlKeepCopied: s.keep_copied_shots = !s.keep_copied_shots; break;
    case kCtlSkipIntro: s.skip_intro = !s.skip_intro; break;
    case kCtlPicker: open_list(a, PopupKind::App); return;
    case kCtlChange: pick_folder(a); return;
    case kCtlClose:
      if (a.clips.may_leave(L"window")) DestroyWindow(a.hwnd);
      return;
    default: return;
  }
  commit(a);
}

// The key message belongs to the key box that has focus, so it goes when focus moves elsewhere.
void set_focus(App& a, int ctl) {
  if (ctl == a.v.focus) return;
  a.v.focus = ctl;
  a.v.key_message.clear();
  if (ctl != kCtlTheme) show_themes(a, false);
}

void move_focus(App& a, bool back) {
  const std::vector<int> stops = stops_of(a.v);
  auto it = std::find(stops.begin(), stops.end(), a.v.focus);
  const int cur = it == stops.end() ? 0 : int(it - stops.begin());
  set_focus(a, stops[size_t(focus_next(cur, int(stops.size()), back))]);
  scroll_to_focus(a);
  redraw(a);
}

// Arrow keys: all four move within a row of segments. Left and Right step a slider or a stepper, and Up and Down move
// focus there and everywhere else.
void arrow(App& a, int delta, bool vertical) {
  const Settings& s = a.v.s;
  const int ctl = a.v.focus;
  // The next of a row of segments, `current` being the chosen one.
  auto segment = [&](int current, int count) { activate(a, {ctl, radio_move(current, count, delta)}, -1); };
  switch (ctl) {
    case kCtlPage: segment(int(a.v.page), 4); break;
    case kCtlTheme: segment(theme_order(s.theme), kThemeCount); break;
    case kCtlFps: {
      auto it = std::find(a.v.fps_values.begin(), a.v.fps_values.end(), s.fps);
      segment(it == a.v.fps_values.end() ? 0 : int(it - a.v.fps_values.begin()), int(a.v.fps_values.size()));
      break;
    }
    case kCtlEncoder: segment(int(s.encoder), kEncoderCount); break;
    case kCtlCameraAspect: segment(int(s.camera_aspect), 3); break;
    case kCtlCameraSize: segment(int(s.camera_size), 3); break;
    case kCtlReplayMinutes: segment(replay_minutes_selected(a.v), 4); break;
    case kCtlReplayMode: segment(int(s.replay_mode), 3); break;
    case kCtlReplayList:
      if (vertical) {
        replay_select(a.v, delta);
        redraw(a);
      }
      break;
    default:
      if (vertical) {
        move_focus(a, delta < 0);
      } else if (is_slider(ctl)) {
        const SliderRange r = slider_range(a, ctl);
        const int was = slider_value(a, ctl), value = slider_step(was, delta, r.lo, r.hi, r.step);
        if (value == was) break;
        set_slider_value(a, ctl, value);
        save_soon(a);
        if (is_sound_slider(ctl)) preview_sound(a, ctl);
      } else if (const PopupKind kind = list_of(ctl); kind != PopupKind::None) {
        step_choice(a, kind, delta);
      }
  }
  if (a.v.popup == PopupKind::None) scroll_to_focus(a);
}

// Space and Enter press it. A row of segments, a slider and the game list take the arrow keys instead.
bool takes_enter(int ctl) {
  switch (ctl) {
    case kCtlPage:
    case kCtlFps:
    case kCtlEncoder:
    case kCtlCameraAspect:
    case kCtlCameraSize:
    case kCtlReplayMinutes:
    case kCtlReplayMode:
    case kCtlReplayList: return false;
    default: return !is_slider(ctl);
  }
}

// A title bar message's point: on the wordmark?
bool on_logo(const App& a, LPARAM lp) {
  POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  ScreenToClient(a.hwnd, &pt);
  const RectI r = metrics(a).fixed(a.v.layout.wordmark);
  return pt.x >= r.l && pt.x < r.r && pt.y >= r.t && pt.y < r.b;
}

void click_logo(App& a) {
  if (a.logo.click(GetTickCount64())) SetTimer(a.hwnd, kFoolsTimer, kFoolsDelayMs, nullptr);
}

// Not in the middle of a drag, behind a dialog or while the window is minimised: then a little later.
void show_fools(App& a) {
  if (GetCapture() == a.hwnd || !IsWindowEnabled(a.hwnd) || IsIconic(a.hwnd)) {
    SetTimer(a.hwnd, kFoolsTimer, 500, nullptr);
    return;
  }
  KillTimer(a.hwnd, kFoolsTimer);
  stop_listening(a);
  close_popup(a);
  show_themes(a, false);
  a.v.hover = {};
  a.clips.hover({});
  a.shots.hover({});
  a.v.fools = true;
  a.v.fools_ms = 0;
  a.fools_start = GetTickCount64();
  if (animations_on()) SetTimer(a.hwnd, kLaughTimer, 15, nullptr);  // otherwise the strip stays still
  redraw(a);
}

void hide_fools(App& a) {
  KillTimer(a.hwnd, kLaughTimer);
  a.v.fools = false;
  redraw(a);
}

void on_keydown(App& a, UINT vk, bool again) {
  if (is_modifier_vk(vk)) return;
  if (a.v.fools) {
    if (vk == VK_ESCAPE) hide_fools(a);
    return;
  }
  const bool by_mouse = !a.v.focus_visible;
  if (by_mouse) {
    a.v.focus_visible = true;
    redraw(a);
  }
  if (vk == VK_TAB && GetKeyState(VK_CONTROL) < 0)
    return set_page(a, Page(radio_move(int(a.v.page), 4, GetKeyState(VK_SHIFT) < 0 ? -1 : 1)));
  if (a.v.popup != PopupKind::None) {
    // Every row is reachable (the list scrolls); a list of just a note has none.
    const int rows = int(a.v.popup_rows.size());
    if (vk == VK_UP || vk == VK_DOWN) {
      if (rows > 0) {
        a.v.popup_hover = radio_move(std::max(a.v.popup_hover, 0), rows, vk == VK_UP ? -1 : 1);
        popup_show_row(a.v, a.v.popup_hover);
        redraw(a);
      }
    } else if (vk == VK_SPACE || (vk == VK_RETURN && a.v.popup != PopupKind::App && a.v.popup != PopupKind::LastSound)) {
      if (rows > 0) pick_row(a, std::clamp(a.v.popup_hover, 0, rows - 1));
      else close_popup(a);
    } else if (vk == VK_RETURN) {  // the app picker and the sound list stay open for ticking: Enter is how it is closed
      close_popup(a);
    } else if (vk == VK_ESCAPE || vk == VK_TAB) {
      close_popup(a);
    }
    return;
  }
  if (!a.v.themes_open && (a.clips.on_key(vk, by_mouse, again) || a.shots.on_key(vk, by_mouse, again))) return;
  switch (vk) {
    case VK_ESCAPE:
      switch (esc_step(a.v.themes_open, a.v.shown.open || a.v.shown.shot, a.v.shown.large)) {
        case EscStep::Themes: show_themes(a, false); break;
        case EscStep::Smaller: a.clips.set_large(false); break;
        case EscStep::Clip:
          if (a.v.shown.shot) a.shots.close();
          else if (a.clips.may_leave(L"esc")) a.clips.close_clip();
          break;
        case EscStep::Window: DestroyWindow(a.hwnd); break;
      }
      break;
    case VK_TAB: move_focus(a, GetKeyState(VK_SHIFT) < 0); break;
    case VK_SPACE:
    case VK_RETURN:
      if (takes_enter(a.v.focus)) activate(a, {a.v.focus, a.v.focus == kCtlTheme ? kThemeToggle : 0}, -1);
      break;
    case VK_DELETE:
      if (a.v.focus == kCtlReplayList) activate(a, {kCtlReplayList, 0}, -1);
      break;
    case VK_LEFT: arrow(a, -1, false); break;
    case VK_RIGHT: arrow(a, 1, false); break;
    case VK_UP: arrow(a, -1, true); break;
    case VK_DOWN: arrow(a, 1, true); break;
  }
}

void on_lbuttondown(App& a, int x, int y) {
  const Metrics m = metrics(a);
  if (a.v.fools) {  // a click beside them closes them and does nothing else
    const RectI r = fools_rect(a.v, m);
    if (x < r.l || x >= r.r || y < r.t || y >= r.b) hide_fools(a);
    return;
  }
  if (a.v.popup != PopupKind::None) {
    const int row = hit_popup(a.v, m, x, y);
    if (row >= 0) pick_row(a, row);
    else if (row == -2) close_popup(a);  // a click outside closes it and does nothing else
    return;
  }
  const CtlRef t = hit(a.v, m, x, y);
  if (a.v.listening >= 0 && t.ctl != kCtlKey0 + a.v.listening) stop_listening(a);
  // The outline is for the keyboard; the game list keeps it, as it also shows which row Delete removes.
  a.v.focus_visible = t.ctl == kCtlReplayList || t.ctl == kCtlReplayRemove;
  redraw(a);
  if (t.ctl != kCtlTheme) show_themes(a, false);
  a.clips.mouse_on(t.ctl);
  a.shots.mouse_on(t.ctl);
  if (t.ctl < 0) return;
  if (t.ctl != kCtlClose) {
    if (t.ctl == kCtlReplayRemove) {  // X is no focus stop: the list takes focus, on that row
      a.v.replay_sel = a.v.replay_top + t.sub;
      set_focus(a, kCtlReplayList);
    } else {
      set_focus(a, t.ctl == kCtlCellDelete ? int(kCtlClipGrid) : t.ctl == kCtlShotCellDelete ? int(kCtlShotGrid) : t.ctl == kCtlBarStrip ? int(kCtlSeek) : t.ctl);
    }
    redraw(a);
  }
  activate(a, t, x, y);
}

void on_mousemove(App& a, int x, int y) {
  if (!a.tracking_leave) {
    TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, a.hwnd, 0};
    a.tracking_leave = TrackMouseEvent(&tme) != FALSE;
  }
  if (a.v.fools) return;
  if (a.dragging >= 0) {
    set_slider(a, a.dragging, x);
    return;
  }
  if (a.clips.dragging()) return a.clips.drag(x, y);
  const Metrics m = metrics(a);
  if (a.v.popup != PopupKind::None) {
    const int row = hit_popup(a.v, m, x, y);
    if (row >= 0 && row != a.v.popup_hover) {
      a.v.popup_hover = row;
      redraw(a);
    }
    return;
  }
  const CtlRef t = hit(a.v, m, x, y);
  if (!(t == a.v.hover)) {
    a.v.hover = t;
    a.clips.hover(t);
    a.shots.hover(t);
    redraw(a);
  }
}

// Client-area point under a design rect?
bool over(const App& a, RectI design, int x, int y) {
  const RectI r = metrics(a).at(design);
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

void on_wheel(App& a, int delta, int x, int y) {
  if (a.v.fools) return;
  const Layout& l = a.v.layout;
  if (a.v.popup != PopupKind::None) {  // an open list takes the wheel: it scrolls its rows, or nothing
    a.wheel_rest += delta;
    const int notches = a.wheel_rest / WHEEL_DELTA;
    a.wheel_rest -= notches * WHEEL_DELTA;
    const int total = popup_total(a.v), visible = popup_of(a.v).rows;
    const int top = list_clamp_top(a.v.popup_top - notches, visible, total);
    if (a.v.popup != PopupKind::CameraTest && notches && top != a.v.popup_top) {
      a.v.popup_top = top;
      redraw(a);
    }
    return;
  }
  const bool clips = a.clips.scrolls(x, y, metrics(a)), shots = a.shots.scrolls(x, y, metrics(a));
  const bool minutes = over(a, l.replay_slider, x, y);
  const bool list = a.v.s.replay_mode != ReplayMode::Desktop && int(a.v.replay_rows.size()) > kReplayRows && over(a, l.replay_list, x, y);
  if (clips || shots || minutes || list) {
    a.wheel_rest += delta;
    const int notches = a.wheel_rest / WHEEL_DELTA;
    a.wheel_rest -= notches * WHEEL_DELTA;
    if (notches && clips) {
      a.clips.scroll(x, y, metrics(a), notches);
    } else if (notches && shots) {
      a.shots.scroll(notches);
    } else if (notches && minutes) {
      a.v.replay_custom = true;
      set_replay_minutes(a, clamp_replay_minutes(clamp_replay_minutes(a.v.s.replay_minutes) + notches));
    } else if (notches) {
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

// Window size for the current scale on the work area `work`: as tall as fits (the rest scrolls).
SIZE window_size(const App& a, const RECT& work) {
  const Size of = a.v.shown.large ? a.v.room : Size{kW, kH};
  return {S(a, of.w), std::min<LONG>(S(a, of.h), work.bottom - work.top)};
}

RECT work_area_of(HMONITOR mon) {
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(mon, &mi);
  return mi.rcWork;
}

// A large clip's window fills its monitor's work area; otherwise it goes back to where it was, or stays in the middle of
// the monitor it was moved to meanwhile.
void fit_window(App& a) {
  a.refit = IsIconic(a.hwnd) != FALSE;  // its size is set once it is back
  if (a.refit) return;
  const bool was_large = !IsRectEmpty(&a.large_at);
  RECT now{};
  GetWindowRect(a.hwnd, &now);
  const HMONITOR mon = MonitorFromRect(&now, MONITOR_DEFAULTTONEAREST);
  const RECT work = work_area_of(mon);
  a.v.room = large_room(a.scale, work.right - work.left, work.bottom - work.top);
  const SIZE sz = window_size(a, work);
  POINT at{work.left + (work.right - work.left - sz.cx) / 2, work.top + (work.bottom - work.top - sz.cy) / 2};
  if (a.v.shown.large) {
    if (!was_large) a.small_at = {now.left, now.top};
    a.large_at = {at.x, at.y, at.x + sz.cx, at.y + sz.cy};
  } else if (was_large) {
    const RECT back{a.small_at.x, a.small_at.y, a.small_at.x + sz.cx, a.small_at.y + sz.cy};
    if (MonitorFromRect(&back, MONITOR_DEFAULTTONULL) == mon) at = a.small_at;
    a.large_at = {};
  } else {
    return;
  }
  a.v.scroll = 0;
  SetWindowPos(a.hwnd, nullptr, at.x, at.y, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
  redraw(a);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  App* ap = g_app;
  if (!ap || !ap->hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
  App& a = *ap;
  if (msg >= ClipsPane::kFirstMsg && msg <= ClipsPane::kLastMsg) {
    a.clips.on_message(msg, lp);
    return 0;
  }
  if (msg >= ShotsPane::kFirstMsg && msg <= ShotsPane::kLastMsg) {
    a.shots.on_message(msg);
    return 0;
  }
  switch (msg) {
    case WM_NCHITTEST: {
      const LRESULT area = DefWindowProcW(hwnd, msg, wp, lp);
      if (area != HTCLIENT || a.v.fools) return area;
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &pt);
      if (pt.y < metrics(a).header_bottom() && hit(a.v, metrics(a), pt.x, pt.y).ctl < 0) return HTCAPTION;
      return HTCLIENT;
    }
    case WM_NCLBUTTONDOWN:  // the header, to drag the window
      show_themes(a, false);
      if (wp == HTCAPTION && on_logo(a, lp)) {  // a click, unless the window was dragged further than a hand slips
        RECT was{}, now{};
        GetWindowRect(hwnd, &was);
        const LRESULT done = DefWindowProcW(hwnd, msg, wp, lp);  // until the button is up
        const int slip = S(a, 8);
        if (GetWindowRect(hwnd, &now) && std::abs(now.left - was.left) <= slip && std::abs(now.top - was.top) <= slip) click_logo(a);
        return done;
      }
      break;
    case WM_CLOSE:  // from the taskbar: the question has to be seen
      if (a.clips.may_leave(L"window")) DestroyWindow(hwnd);
      else if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
      return 0;
    case WM_NCLBUTTONDBLCLK:
      if (wp == HTCAPTION) {  // fixed size: no maximise. Every second fast click comes as this
        if (on_logo(a, lp)) click_logo(a);
        return 0;
      }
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
          if (a.clips.may_leave(L"window")) DestroyWindow(hwnd);
          return 0;
        }
        break;
      }
      on_keydown(a, UINT(wp), (lp & (1 << 30)) != 0);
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
    case kMsgSessions:
      a.sessions_looking = false;
      if (a.v.sessions_used != uint64_t(wp)) {
        a.v.sessions_used = uint64_t(wp);
        redraw(a);
      }
      return 0;
    case WM_LBUTTONDOWN:
      on_lbuttondown(a, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
      if (std::exchange(a.record_down, false) && msg == WM_LBUTTONUP) {
        ReleaseCapture();
        if (hit(a.v, metrics(a), GET_X_LPARAM(lp), GET_Y_LPARAM(lp)).ctl == kCtlRecord) toggle_record(a);
      }
      end_drag(a);
      a.clips.end_drag();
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
        a.clips.hover({});
        a.shots.hover({});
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
        show_themes(a, false);
      } else {
        a.mics.reset();  // one may have been plugged in meanwhile
        a.cams.reset();
        a.sizes.reset();
        refresh_games_on_activation(a);  // a library scan, about 7 ms here; throttled
        a.clips.look();
        a.shots.look();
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
      } else if (wp == kGameTimer) {
        if (!IsIconic(hwnd)) look_for_game(a);
      } else if (wp == kSessionsTimer) {
        look_at_sessions(a);
      } else if (wp == kSightTimer) {
        look_at_tray(a);
        look_at_picture(a);
      } else if (wp == kArtTimer) {
        art_tick(a);
      } else if (wp == kFoolsTimer) {
        show_fools(a);
      } else if (wp == kLaughTimer) {
        a.v.fools_ms = GetTickCount64() - a.fools_start;
        if (!IsIconic(hwnd)) redraw(a);
      } else if (wp == kSavedTimer) {
        KillTimer(hwnd, kSavedTimer);
        a.v.saved_visible = false;
        redraw(a);
      } else if (wp >= ClipsPane::kFirstTimer && wp <= ClipsPane::kLastTimer) {
        a.clips.on_timer(wp);
        if (!a.v.shown.edits && a.v.popup >= PopupKind::LastCrop) close_popup(a);  // its clip is gone
      } else if (wp >= ShotsPane::kFirstTimer && wp <= ShotsPane::kLastTimer) {
        a.shots.on_timer(wp);
      }
      return 0;
    case WM_SIZE:
      if (wp == SIZE_MINIMIZED) a.clips.rest();
      a.client_h = HIWORD(lp);
      a.gfx.resize(LOWORD(lp), HIWORD(lp));
      set_scroll(a, a.v.scroll);
      redraw(a);
      if (wp != SIZE_MINIMIZED && a.refit) fit_window(a);
      return 0;
    case WM_EXITSIZEMOVE:
    case WM_DISPLAYCHANGE:  // a large clip's window fills the monitor it is on now
      if (a.v.shown.large) {
        fit_window(a);
        a.clips.set_scale(a.scale);
      }
      break;
    case WM_DPICHANGED: {
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      const RECT work = work_area_of(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST));
      a.scale = fit_scale(float(HIWORD(wp)) / 96.0f, work.right - work.left);
      a.v.room = large_room(a.scale, work.right - work.left, work.bottom - work.top);
      const SIZE sz = window_size(a, work);
      SetWindowPos(hwnd, nullptr, r->left, r->top, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
      a.gfx.set_scale(a.scale);
      a.clips.set_scale(a.scale);
      a.shots.set_scale(a.scale);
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
      paint(a.gfx, a.v, metrics(a));
      const HRESULT hr = a.gfx.end();
      EndPaint(hwnd, &ps);
      if (hr == D2DERR_RECREATE_TARGET) redraw(a);
      start_art(a);
      return 0;
    }
    case WM_DESTROY:
      if (a.save_pending) {  // flush the last step; commit() would repaint a dying window
        a.save_pending = false;
        if (save_settings(a.ini, a.v.s))
          if (HWND tray = find_tray()) PostMessageW(tray, WM_JAVIL_RELOAD, 0, 0);
      }
      KillTimer(hwnd, kStepTimer);
      stop_listening(a);
      a.clips.stop();
      a.shots.stop();
      a.mic.stop();
      if (listen_busy(a.v.listen)) stop_wav();
      drop_listen_job(a);
      a.cam.stop();
      KillTimer(hwnd, kMeterTimer);
      KillTimer(hwnd, kCameraTimer);
      KillTimer(hwnd, kSavedTimer);
      KillTimer(hwnd, kGameTimer);
      KillTimer(hwnd, kSightTimer);
      KillTimer(hwnd, kArtTimer);
      KillTimer(hwnd, kFoolsTimer);
      KillTimer(hwnd, kLaughTimer);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

int run_window(App& a, int line, int symbol) {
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
  // Asked once, at open: later rebinds tell their own outcome, and a reload posted after a commit would race it.
  a.v.keys_in_use = query_keys_not_held(a.v.s);
  a.v.mic_name = mic_name_of(a.v.s.mic_device);  // once: painting never asks the devices
  // INSTANT REPLAY: CUSTOM unless the saved length is a preset; the seen games are read once (the tray owns the file).
  a.v.replay_custom = !is_replay_preset(a.v.s.replay_minutes);
  a.v.replay_rules = build_game_rules(a.v.s);
  a.v.replay_seen = read_seen_file();
  rebuild_replay_rows(a.v);
  a.games_scanned = GetTickCount64();  // the first activation, just after the window shows, does not scan again
  // The note about taken keys must be seen, but showing its page is not the user's choice: it is not saved.
  a.v.page = a.v.keys_in_use ? Page::ReplayKeys : load_page(a.ini);
  a.v.focus_visible = false;
  // The tray's line for this run; without one, another than last time. The next run picks a different one.
  const int last_line = load_header_line(a.ini);
  a.v.header_line = line >= 0 ? line : next_header_line(last_line, std::random_device{}());
  if (a.v.header_line != last_line) save_header_line(a.ini, a.v.header_line);
  const int last_symbol = load_symbol(a.ini);
  a.v.symbol = symbol >= 0 ? symbol : next_symbol(last_symbol, std::random_device{}());
  if (a.v.symbol != last_symbol) save_symbol(a.ini, a.v.symbol);
  relayout(a.v);

  // Created hidden on the cursor's monitor so GetDpiForWindow gives that monitor's scale, then sized and centred.
  POINT cursor{};
  GetCursorPos(&cursor);
  const RECT work = work_area_of(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY));
  HWND hwnd = CreateWindowExW(0, kSettingsClass, L"JAVIL SETTINGS", WS_POPUP | WS_MINIMIZEBOX, work.left, work.top, 1,
                              1, nullptr, nullptr, inst, nullptr);
  if (!hwnd) return 1;
  a.hwnd = hwnd;
  a.scale = fit_scale(float(GetDpiForWindow(hwnd)) / 96.0f, work.right - work.left);
  const SIZE sz = window_size(a, work);
  SetWindowPos(hwnd, nullptr, work.left + (work.right - work.left - sz.cx) / 2,
               work.top + (work.bottom - work.top - sz.cy) / 2, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
  if (!a.gfx.init_hwnd(hwnd)) {
    DestroyWindow(hwnd);
    return 1;
  }
  a.gfx.set_scale(a.scale);
  look_for_game(a);
  ask_state(a);
  SetTimer(hwnd, kGameTimer, kGameLookMs, nullptr);
  a.art_seen = animations_on();
  SetTimer(hwnd, kSightTimer, 1000, nullptr);
  look_at_sessions(a);
  SetTimer(hwnd, kSessionsTimer, kSessionsLookMs, nullptr);
  a.clips.start(hwnd, a.scale, a.v.save_dir_shown, [&a](Page page, bool chosen) {
    show_page(a, page);
    if (chosen) save_page(a.ini, page);
  }, [&a] { fit_window(a); });
  a.shots.start(hwnd, a.scale, a.v.save_dir_shown);
  a.shots.changed();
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

int run_settings(bool intro, int line, std::optional<IntroScene> scene, int symbol) {
  if (HWND existing = FindWindowW(kSettingsClass, nullptr)) {  // only one settings window
    SetForegroundWindow(existing);
    return 0;
  }
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  if (intro && !scene) {  // another picture than last time; the rare one does not count
    scene = next_intro_scene(load_intro(settings_path()), std::random_device{}());
    if (*scene != IntroScene::Dust) save_intro(settings_path(), *scene);
  }
  if (intro && run_intro(*scene) == IntroResult::Quit) {
    CoUninitialize();
    return 0;
  }
  int rc = 1;
  {
    App app;  // its Gfx and COM objects are released here, before CoUninitialize
    g_app = &app;
    rc = run_window(app, line, symbol);
    g_app = nullptr;
  }
  CoUninitialize();
  return rc;
}

bool render_settings_png(const std::wstring& path, ThemeId theme, float scale, int symbol, int page, int focus, int popup, bool sample,
                         bool themes, bool clip_open, double art_s, int fools_ms, Size large, bool sessions) {
  View v;
  v.fools = fools_ms >= 0;
  v.fools_ms = uint64_t(std::max(0, fools_ms));
  v.art_s = art_s;
  v.symbol = symbol;
  v.themes_open = themes;
  v.s = default_settings();
  v.s.theme = theme;
  v.page = Page(page);
  v.shown.open = clip_open && v.page != Page::Shots;
  v.shown.shot = clip_open && v.page == Page::Shots;
  v.shown.large = v.shown.open && large.w > 0;
  v.room = large_room(1.0f, large.w, large.h);
  v.shots.scanned = true;
  v.clips.scanned = true;
  v.fps_values = {24, 30, 60, 120};
  v.save_dir_shown = L"C:\\VIDEOS\\JAVIL";
  v.focus = focus;
  v.focus_visible = focus >= 0;
  if (sample) {
    v.game = L"Example Game One";
    v.capture = {.known = true, .replay_on = true, .replay_running = true};
    v.s.mic = v.s.noise_suppression = v.s.camera = v.s.replay = v.s.app_sound = v.s.sessions = true;
    v.sessions_used = 31'200'000'000;
    v.replay_rows = {{L"C:\\one.exe", L"EXAMPLE GAME ONE", GameSource::Steam, false, true},
                     {L"C:\\three.exe", L"EXAMPLE GAME THREE AND MORE", GameSource::Added, true, false},
                     {L"C:\\two.exe", L"EXAMPLE GAME TWO", GameSource::BattleNet, false, true}};
    v.mic_test = MicTestState::Running;
    v.mic_level = 0.6f;
    v.saved_visible = true;
    v.keys_in_use = 1u << int(HotkeyAction::Window);
    sample_clips(v, scale);
    if (sessions) sample_sessions(v);
    sample_shots(v, scale);
  }
  show_clips(v);
  if (v.page == Page::Shots) show_shots(v);
  v.popup = PopupKind(popup);
  switch (v.popup) {
    case PopupKind::Resolution:
      for (int i = 0; i < kResolutionCount; ++i) v.popup_rows.push_back(resolution_text(resolution_at(i)));
      v.popup_selected = 0;
      break;
    case PopupKind::Position:
      for (int i = 0; i < 4; ++i) v.popup_rows.emplace_back(camera_corner_label(CameraCorner(i)));
      v.popup_selected = 3;
      break;
    case PopupKind::LastCrop:
      v.popup_rows = crop_names();
      v.popup_selected = 2;
      break;
    case PopupKind::LastSize:
      v.popup_rows = size_names();
      v.popup_selected = 2;
      break;
    case PopupKind::LastSound: v.popup_rows = sound_rows(v.clips.open); break;
    case PopupKind::None:
    case PopupKind::CameraTest: break;
    default:
      v.popup_rows = {L"[x] FIRST CHOICE", L"[ ] SECOND CHOICE", L"[ ] THIRD CHOICE"};
      v.popup_hover = 1;
      v.popup_note = L"TICK UP TO 8 PROGRAMS.";
  }
  relayout(v);
  const int w = int(std::lround(v.layout.size.w * double(scale))), h = int(std::lround(v.layout.size.h * double(scale)));
  Gfx g;
  if (!g.init_wic(UINT(w), UINT(h))) return false;
  g.set_scale(scale);
  g.set_aliased_text(true);
  g.begin();
  paint(g, v, {scale, h, 0});
  if (FAILED(g.end())) return false;
  return g.save_png(path);
}

}  // namespace javil
