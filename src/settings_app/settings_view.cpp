#include "settings_app/settings_view.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/backdrop.h"
#include "core/camera_logic.h"
#include "core/dither.h"
#include "core/replay_logic.h"
#include "core/settings_model.h"
#include "core/wordmark.h"
#include "ui/resource_ids.h"
#include "ui/widgets.h"

namespace javil {
namespace {

// Share of the backdrop's darkest tone that is inked. Under 1, so even solid black areas of the art keep some base
// cells and read as dither rather than a flat block. Text never relies on it: labels and controls sit on base plates.
constexpr float kBackdropStrength = 0.9f;

constexpr int kPreviewW = 240, kPreviewH = 135;  // the position popup's screen (design px)
constexpr int kTestLineH = 16;                    // the TEST popup's status line under the image
constexpr int kCameraSlot = 0;                    // Gfx::video_frame slot of the camera preview (one popup at a time)

struct Placed {
  CtlRef ref;
  std::unique_ptr<Widget> w;
};

template <class T>
T& add(std::vector<Placed>& out, CtlRef ref, RectI rect) {
  auto w = std::make_unique<T>();
  T& r = *w;
  r.rect = rect;
  out.push_back({ref, std::move(w)});
  return r;
}

// A device drop-down's text, padded so its brackets span the button like a field.
std::wstring field_label(std::wstring s, size_t chars) {
  if (s.size() < chars) s.resize(chars, L' ');
  return s;
}

std::wstring mic_choice_label(const SettingsView& v) {
  if (v.s.mic_device.empty() || v.mic_name.empty()) return kDefaultMicrophone;
  return device_label(v.mic_name, kMicDeviceChars);
}

std::wstring camera_choice_label(const Settings& s) {
  if (s.camera_device.empty() || s.camera_name.empty()) return L"FIRST CAMERA";
  return device_label(s.camera_name, kCameraDeviceChars);
}

// The drop-down button a list popup opens under.
RectI popup_button(const SettingsView& v) {
  const SettingsLayout& l = v.layout;
  switch (v.popup) {
    case PopupKind::App: return l.picker;
    case PopupKind::Encoder: return l.encoder;
    case PopupKind::MicDevice: return l.mic_device;
    case PopupKind::Camera: return l.camera_device;
    case PopupKind::CameraRes: return l.camera_res;
    case PopupKind::Position: return l.camera_pos;
    case PopupKind::CameraTest: return l.camera_test;
    case PopupKind::None: break;
  }
  return {};
}

int resolution_selected(const Settings& s) { return resolution_index(s.resolution); }

int fps_selected(const SettingsView& v) {
  auto it = std::find(v.fps_values.begin(), v.fps_values.end(), v.s.fps);
  return it == v.fps_values.end() ? -1 : int(it - v.fps_values.begin());
}

// Every control in the scrolled content, with hover and focus applied.
std::vector<Placed> content_widgets(const SettingsView& v, const ViewMetrics& m) {
  const SettingsLayout& l = v.layout;
  std::vector<Placed> out;
  const int res_sel = resolution_selected(v.s);
  for (int i = 0; i < kResolutionCount; ++i) {
    Radio& r = add<Radio>(out, {kCtlRes, i}, m.content(l.res[size_t(i)]));
    r.label = resolution_label(resolution_at(i));
    r.selected = i == res_sel;
    r.focus = r.selected && v.focus == kCtlRes;
  }
  const int fps_sel = fps_selected(v);
  for (int i = 0; i < int(l.fps.size()); ++i) {
    Radio& r = add<Radio>(out, {kCtlFps, i}, m.content(l.fps[size_t(i)]));
    r.label = std::to_wstring(v.fps_values[size_t(i)]);
    r.selected = i == fps_sel;
    r.focus = r.selected && v.focus == kCtlFps;
  }
  {
    Slider& sl = add<Slider>(out, {kCtlBitrate, 0}, m.content(l.bitrate));
    sl.min_value = kBitrateMinMbps;
    sl.max_value = kBitrateMaxMbps;
    sl.step = kBitrateStepMbps;
    sl.value = v.s.bitrate_mbps;
    sl.focus = v.focus == kCtlBitrate;
  }
  auto check = [&](int ctl, RectI rect, const wchar_t* label, bool on) {
    Checkbox& c = add<Checkbox>(out, {ctl, 0}, m.content(rect));
    c.label = label;
    c.checked = on;
    c.focus = v.focus == ctl;
  };
  check(kCtlDrawing, l.drawing, L"DRAWING WHILE RECORDING", v.s.drawing);
  check(kCtlMic, l.mic, L"MICROPHONE", v.s.mic);
  Button& test = add<Button>(out, {kCtlMicTest, 0}, m.content(l.mic_test));
  const bool testing = v.mic_test == MicTestState::Opening || v.mic_test == MicTestState::Running;
  test.label = testing && !listen_busy(v.listen) ? L"STOP" : L"TEST";  // LISTEN moves the bar too, with its own STOP
  test.focus = v.focus == kCtlMicTest;
  auto drop = [&](int ctl, RectI rect, std::wstring label, PopupKind kind) {
    Button& b = add<Button>(out, {ctl, 0}, m.content(rect));
    b.label = std::move(label);
    b.focus = v.focus == ctl;
    b.pressed = v.popup == kind;
  };
  drop(kCtlMicDevice, l.mic_device, field_label(mic_choice_label(v), kMicDeviceChars), PopupKind::MicDevice);
  check(kCtlNoise, l.noise, L"NOISE SUPPRESSION", v.s.noise_suppression);
  Button& listen = add<Button>(out, {kCtlListen, 0}, m.content(l.listen));
  listen.label = listen_busy(v.listen) ? L"STOP" : L"LISTEN";
  listen.focus = v.focus == kCtlListen;
  check(kCtlAppSound, l.app_sound, L"APPLICATION SOUND", v.s.app_sound);
  Button& picker = add<Button>(out, {kCtlPicker, 0}, m.content(l.picker));
  picker.label = app_choices_label(v.s.app_exes, kPickerLabelChars);
  picker.focus = v.focus == kCtlPicker;
  picker.pressed = v.popup == PopupKind::App;
  check(kCtlSysSound, l.sys_sound, L"ALL SYSTEM SOUNDS", v.s.system_sound);
  check(kCtlSeparateTracks, l.separate, L"SEPARATE TRACKS", v.s.separate_tracks);
  check(kCtlCamera, l.camera, L"WEBCAM", v.s.camera);
  drop(kCtlCameraDevice, l.camera_device, field_label(camera_choice_label(v.s), kCameraDeviceChars), PopupKind::Camera);
  drop(kCtlCameraRes, l.camera_res, camera_res_label(v.s.camera_w, v.s.camera_h), PopupKind::CameraRes);
  Button& cam_test = add<Button>(out, {kCtlCameraTest, 0}, m.content(l.camera_test));
  cam_test.label = v.popup == PopupKind::CameraTest ? L"STOP" : L"TEST";
  cam_test.focus = v.focus == kCtlCameraTest;
  for (int i = 0; i < 3; ++i) {
    Radio& r = add<Radio>(out, {kCtlCameraAspect, i}, m.content(l.camera_aspect[size_t(i)]));
    r.label = camera_aspect_label(CameraAspect(i));
    r.selected = v.s.camera_aspect == CameraAspect(i);
    r.focus = r.selected && v.focus == kCtlCameraAspect;
  }
  for (int i = 0; i < 3; ++i) {
    Radio& r = add<Radio>(out, {kCtlCameraSize, i}, m.content(l.camera_size[size_t(i)]));
    r.label = camera_size_label(CameraSize(i));
    r.selected = v.s.camera_size == CameraSize(i);
    r.focus = r.selected && v.focus == kCtlCameraSize;
  }
  drop(kCtlCameraPos, l.camera_pos, std::wstring(camera_corner_label(v.s.camera_corner)), PopupKind::Position);
  check(kCtlCameraOnScreen, l.camera_on_screen, L"SHOW ME ON SCREEN WHILE RECORDING", v.s.camera_on_screen);
  check(kCtlReplay, l.replay, L"INSTANT REPLAY", v.s.replay);
  {
    const int sel = replay_minutes_selected(v);
    const wchar_t* labels[4] = {L"5", L"10", L"20", L"CUSTOM"};
    for (int i = 0; i < 4; ++i) {
      Radio& r = add<Radio>(out, {kCtlReplayMinutes, i}, m.content(l.replay_minutes[size_t(i)]));
      r.label = labels[i];
      r.selected = i == sel;
      r.focus = r.selected && v.focus == kCtlReplayMinutes;
    }
    if (v.replay_custom) {
      Button& minus = add<Button>(out, {kCtlReplayMinus, 0}, m.content(l.replay_step_minus));
      minus.label = L"-";
      minus.focus = v.focus == kCtlReplayMinus;
      Button& plus = add<Button>(out, {kCtlReplayPlus, 0}, m.content(l.replay_step_plus));
      plus.label = L"+";
      plus.focus = v.focus == kCtlReplayPlus;
    }
    check(kCtlReplayMic, l.replay_mic, L"MIC IN REPLAYS", v.s.replay_mic);
    check(kCtlReplayCamera, l.replay_camera, L"WEBCAM IN REPLAYS", v.s.replay_camera);
    for (int i = 0; i < 3; ++i) {
      Radio& r = add<Radio>(out, {kCtlReplayMode, i}, m.content(l.replay_mode[size_t(i)]));
      r.label = i == 0 ? L"GAMES" : i == 1 ? L"DESKTOP" : L"AUTO";
      r.selected = i == int(v.s.replay_mode);
      r.focus = r.selected && v.focus == kCtlReplayMode;
    }
    // DESKTOP greys the games list out: no buttons, no rows to click.
    if (v.s.replay_mode != ReplayMode::Desktop) {
      Button& refresh = add<Button>(out, {kCtlReplayRefresh, 0}, m.content(l.replay_refresh));
      refresh.label = L"REFRESH";
      refresh.focus = v.focus == kCtlReplayRefresh;
      Button& add_game = add<Button>(out, {kCtlReplayAdd, 0}, m.content(l.replay_add));
      add_game.label = L"ADD GAME";
      add_game.focus = v.focus == kCtlReplayAdd;
      // [ X ] takes clicks and hover only: the list has one row-level focus highlight, so no 4 px ring spills into the
      // next row (the rows sit 20 px apart).
      for (int i = 0; i < kReplayListRows; ++i) {
        if (v.replay_top + i >= int(v.replay_rows.size())) break;
        Button& x = add<Button>(out, {kCtlReplayRemove, i}, m.content(l.replay_rows[size_t(i)].remove));
        x.label = L"X";
      }
    }
  }
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    KeyBox& k = add<KeyBox>(out, {kCtlKey0 + a, 0}, m.content(l.key_box[size_t(a)]));
    k.hotkey = v.s.hotkeys[size_t(a)];
    k.state.phase = v.listening == a ? KeyBoxState::Listening : KeyBoxState::Idle;
    k.listen_ms = v.listen_ms;
    k.focus = v.focus == kCtlKey0 + a;
    k.in_use = (v.keys_in_use & (1u << a)) != 0;
  }
  for (int i = 0; i < 5; ++i) {
    Radio& r = add<Radio>(out, {kCtlTheme, i}, m.content(l.theme[size_t(i)]));
    r.label = theme_label(ThemeId(i));
    r.selected = v.s.theme == ThemeId(i);
    r.focus = r.selected && v.focus == kCtlTheme;
  }
  Button& change = add<Button>(out, {kCtlChange, 0}, m.content(l.change));
  change.label = L"CHANGE";
  change.focus = v.focus == kCtlChange;
  check(kCtlAutostart, l.autostart, L"START WITH WINDOWS", v.s.start_with_windows);
  check(kCtlSkipIntro, l.skip_intro, L"SKIP INTRO", v.s.skip_intro);
  for (int i = 0; i < kSoundSliderCount; ++i) {
    Slider& sl = add<Slider>(out, {kCtlSound0 + i, 0}, m.content(l.sound[size_t(i)]));
    sl.min_value = 0;
    sl.max_value = 100;
    sl.step = 10;
    sl.value = sound_volume_for(v.s, sound_slider_sound(i));
    sl.focus = v.focus == kCtlSound0 + i;
  }
  if (!v.advanced) {
    Button& adv = add<Button>(out, {kCtlAdvanced, 0}, m.content(l.advanced));
    adv.label = L"ADVANCED";
    adv.focus = v.focus == kCtlAdvanced;
  } else {
    Button& enc = add<Button>(out, {kCtlEncoder, 0}, m.content(l.encoder));
    enc.label = std::wstring(encoder_label(v.s.encoder));
    enc.focus = v.focus == kCtlEncoder;
    enc.pressed = v.popup == PopupKind::Encoder;
  }
  // A folded card's controls are not there: not painted, not hit, not focused.
  std::erase_if(out, [&](const Placed& p) {
    const int c = ctl_card(p.ref.ctl);
    return c >= 0 && !l.cards[size_t(c)].open;
  });
  for (Placed& p : out) p.w->hover = v.popup == PopupKind::None && p.ref == v.hover;
  return out;
}

// The position popup's 240 x 135 screen inside its border (design px); its rows follow.
RectI position_screen(const RectI& p) {
  return {p.l + kSettingsBorder, p.t + kSettingsBorder, p.l + kSettingsBorder + kPreviewW,
          p.t + kSettingsBorder + kPreviewH};
}

// The rows of a list popup. Position's start under its screen: their own top border falls on the screen's last two
// rows, which the screen then paints over, so the screen keeps its full height.
ListPopup make_popup(const SettingsView& v, const ViewMetrics& m) {
  ListPopup lp;
  lp.rows = v.popup_rows;
  lp.note = v.popup_note;
  lp.selected = v.popup_selected;
  RectI r = settings_popup(v).rect;
  if (v.popup == PopupKind::Position) r.t = position_screen(r).b - kSettingsBorder;
  lp.rect = m.content(r);
  lp.hover_row = v.popup_hover;
  lp.top = v.popup_top;
  return lp;
}

Button close_button(const SettingsView& v, const ViewMetrics& m) {
  Button b;
  b.rect = m.fixed(v.layout.close);
  b.label = L"X";
  b.primary = true;  // dither fill and bold base text, like the strip; inverts on hover
  b.hover = v.popup == PopupKind::None && v.hover == CtlRef{kCtlClose, 0};
  return b;
}

// The microphone test's level bar: segments lit from the left up to the level, each coloured by where it sits (green,
// yellow, red); unlit ones in the dither colour. When the mic can't be used, what went wrong instead.
void paint_mic_meter(Gfx& g, const SettingsView& v, const ViewMetrics& m, const Palette& pal) {
  const RectI r = m.content(v.layout.mic_meter);
  const int pad = m.S(2);
  const std::wstring_view msg = mic_test_message(v.mic_test);
  if (!msg.empty()) {
    const TextStyle st{12.0f * m.scale, true, TextStyle::Left};
    const RectI row = m.content({v.layout.mic_meter.l, v.layout.mic.t, v.layout.mic_meter.r, v.layout.mic.b});
    const std::wstring text(msg);
    g.fill({row.l - pad, row.t - pad, std::min(row.r, row.l + g.measure(text, st).w) + pad, row.b + pad}, pal.base);
    g.text(text, row, pal.highlight, st);
    return;
  }
  g.fill({r.l - pad, r.t - pad, r.r + pad, r.b + pad}, pal.base);
  const int seg = std::max(1, m.S(4)), gap = std::max(1, m.S(2));
  const int n = std::max(1, (r.w() + gap) / (seg + gap));
  const int lit = int(std::lround(double(std::clamp(v.mic_level, 0.0f, 1.0f)) * n));
  for (int i = 0; i < n; ++i) {
    const int x = r.l + i * (seg + gap);
    g.fill({x, r.t, x + seg, r.b}, i < lit ? meter_colour((float(i) + 0.5f) / float(n)) : pal.dither);
  }
}

// What LISTEN is doing, next to its button.
void paint_listen_status(Gfx& g, const SettingsView& v, const ViewMetrics& m, const Palette& pal) {
  const std::wstring text = listen_status(v.listen, v.listen_left);
  if (text.empty()) return;
  const int pad = m.S(2);
  const TextStyle st{12.0f * m.scale, true, TextStyle::Left};
  const RectI row = m.content(v.layout.listen_status);
  g.fill({row.l - pad, row.t, std::min(row.r, row.l + g.measure(text, st).w) + pad, row.b}, pal.base);
  g.text(text, row, pal.highlight, st);
}

// A dithered stand-in for the screen or the image: base with every other one-design-px cell in the dither colour.
void paint_screen(Gfx& g, const ViewMetrics& m, const Palette& pal, RectI r) {
  g.fill(r, pal.base);
  g.dither_cover(r, pal.dither, 0.5f, std::max(1, m.S(1)));
}

// The newest camera frame, cropped to the overlay's aspect, scaled into `dst` (physical px). False when there is none
// to show: not streaming yet, failed, or no frame so far.
bool paint_camera_frame(Gfx& g, const SettingsView& v, RectI dst) {
  const CameraFrame& f = v.camera_frame;
  if (v.camera_state != CameraState::Running || f.w <= 0 || f.h <= 0 || f.px.size() != size_t(f.w) * size_t(f.h))
    return false;
  g.video_frame(kCameraSlot, f.w, f.h, f.px, camera_crop({f.w, f.h}, v.s.camera_aspect), dst);
  return true;
}

// What went wrong with the camera, centred in `area` on a base plate (as the microphone meter shows its errors).
void paint_camera_message(Gfx& g, const SettingsView& v, const ViewMetrics& m, const Palette& pal, RectI area) {
  const std::wstring_view msg = camera_message(v.camera_state);
  if (msg.empty()) return;
  const TextStyle st{12.0f * m.scale, true, TextStyle::Center};
  const std::wstring text(msg);
  const int w = std::min(g.measure(text, st).w, area.w() - 2 * m.S(4));
  const int cx = (area.l + area.r) / 2, cy = (area.t + area.b) / 2, pad = m.S(2);
  const RectI row{cx - w / 2, cy - m.S(8), cx - w / 2 + w, cy + m.S(8)};
  g.fill({row.l - pad, row.t - pad, row.r + pad, row.b + pad}, pal.base);
  g.text(text, row, pal.highlight, st);
}

// POSITION: a dithered screen with the camera where it would sit (the hovered row's corner, else the saved one), then
// the four corners. Until there is an image the camera is a base plate with an outline; a failure is told on the
// screen, as the overlay is too small to hold the message.
void paint_position_popup(Gfx& g, const SettingsView& v, const ViewMetrics& m, const Palette& pal) {
  const RectI p = settings_popup(v).rect;
  make_popup(v, m).paint(g, pal, m.scale);
  const RectI sd = position_screen(p);
  const RectI screen = m.content(sd);
  paint_screen(g, m, pal, screen);
  const CameraCorner c = v.popup_hover >= 0 ? CameraCorner(std::clamp(v.popup_hover, 0, 3)) : v.s.camera_corner;
  const RectI cr = camera_rect({sd.w(), sd.h()}, v.s.camera_aspect, v.s.camera_size, c);
  if (cr.w() > 0 && cr.h() > 0) {
    const RectI cam = m.content({sd.l + cr.l, sd.t + cr.t, sd.l + cr.r, sd.t + cr.b});
    if (!paint_camera_frame(g, v, cam)) {
      g.fill(cam, pal.base);
      g.frame(cam, pal.highlight, std::max(1, m.S(1)));
    }
  }
  paint_camera_message(g, v, m, pal, screen);
  g.frame(m.content(p), pal.highlight, m.S(kSettingsBorder));
}

// TEST: the frame cropped to the overlay's aspect at 240 px wide, then the capture size and rate once streaming.
void paint_camera_test(Gfx& g, const SettingsView& v, const ViewMetrics& m, const Palette& pal) {
  const RectI t = settings_popup(v).rect;
  const int bd = kSettingsBorder;
  const RectI img_d{t.l + bd, t.t + bd, t.r - bd, t.b - bd - kTestLineH};
  g.fill(m.content(t), pal.base);
  const RectI img = m.content(img_d);
  if (!paint_camera_frame(g, v, img)) paint_screen(g, m, pal, img);
  paint_camera_message(g, v, m, pal, img);
  if (v.camera_state == CameraState::Running && v.camera_mode.w > 0) {
    const std::wstring line = camera_test_line(v.camera_mode.w, v.camera_mode.h, v.camera_mode.fps);
    g.text(line, m.content({img_d.l, img_d.b, img_d.r, t.b - bd}), pal.highlight,
           {12.0f * m.scale, false, TextStyle::Center});
  }
  g.frame(m.content(t), pal.highlight, m.S(bd));
}

}  // namespace

const ToneMap* backdrop_art() {
  static const std::optional<ToneMap> art = [] {
    const void* data = nullptr;
    DWORD size = 0;
    return load_rcdata(IDR_BACKDROP, data, size) ? parse_tone_map(data, size) : std::nullopt;
  }();
  return art ? &*art : nullptr;
}

int ViewMetrics::S(int v) const { return int(std::lround(double(v) * double(scale))); }
RectI ViewMetrics::fixed(RectI r) const { return {S(r.l), S(r.t), S(r.r), S(r.b)}; }
RectI ViewMetrics::content(RectI r) const { return {S(r.l), S(r.t - scroll), S(r.r), S(r.b - scroll)}; }

std::vector<int> focus_stops(const SettingsView& sv) {
  return settings_focus_stops(sv.open, sv.replay_custom, !sv.replay_rows.empty(), sv.advanced, sv.s.replay_mode);
}

int replay_minutes_selected(const SettingsView& v) {
  if (v.replay_custom || !is_replay_preset(v.s.replay_minutes)) return 3;
  for (int i = 0; i < 3; ++i)
    if (kReplayPresets[i] == v.s.replay_minutes) return i;
  return 3;
}

std::wstring replay_estimate_text(const SettingsView& v) {
  return replay_estimate_label(
      replay_estimate_bytes(v.s.bitrate_mbps, clamp_replay_minutes(v.s.replay_minutes)));
}

void rebuild_replay_rows(SettingsView& v) {
  v.replay_rows = replay_game_rows(v.replay_rules, v.replay_seen, v.s.replay_games, v.s.replay_excluded);
  replay_select(v, 0);
}

void replay_select(SettingsView& v, int delta) {
  const ReplayListPos p = replay_list_select({v.replay_sel, v.replay_top}, int(v.replay_rows.size()), kReplayListRows, delta);
  v.replay_sel = p.sel;
  v.replay_top = p.top;
}

void replay_scroll(SettingsView& v, int delta) {
  const ReplayListPos p = replay_list_scroll({v.replay_sel, v.replay_top}, int(v.replay_rows.size()), kReplayListRows, delta);
  v.replay_sel = p.sel;
  v.replay_top = p.top;
}

PopupPlacement settings_popup(const SettingsView& v) {
  if (v.popup == PopupKind::None) return {};
  if (v.popup == PopupKind::Position) return position_popup(v.layout);
  if (v.popup == PopupKind::CameraTest) return {camera_test_popup(v.layout, v.s.camera_aspect), 0};
  if (v.popup == PopupKind::Encoder) return encoder_popup(v.layout, kEncoderCount, kEncoderLabelChars);
  size_t widest = v.popup_note.size();
  for (const auto& r : v.popup_rows) widest = std::max(widest, r.size());
  const int n = int(v.popup_rows.size()) + (v.popup_note.empty() ? 0 : 1);
  return list_popup_under(v.layout, popup_button(v), n, widest);
}

int hit_popup(const SettingsView& v, const ViewMetrics& m, int x, int y) {
  const RectI r = m.content(settings_popup(v).rect);
  if (x < r.l || x >= r.r || y < r.t || y >= r.b) return -2;
  if (v.popup == PopupKind::CameraTest) return -1;
  return make_popup(v, m).hit_test(x, y, m.scale);
}

CtlRef hit_settings(const SettingsView& v, const ViewMetrics& m, int x, int y) {
  if (y < m.title_bottom()) {
    return close_button(v, m).contains(x, y) ? CtlRef{kCtlClose, 0} : CtlRef{};
  }
  if (y >= m.content_bottom()) return {};
  const int rows = std::clamp(int(v.replay_rows.size()) - v.replay_top, 0, kReplayListRows);
  for (const CtlRect& c : control_rects(v.layout, v.replay_custom, rows, v.advanced, v.s.replay_mode)) {
    const RectI r = m.content(c.rect);
    if (x >= r.l && x < r.r && y >= r.t && y < r.b) return c.ref;
  }
  return {};
}

RectI focus_rect(const SettingsView& v, int ctl) {
  const SettingsLayout& l = v.layout;
  if (const int fc = fold_card(ctl); fc >= 0) return l.cards[size_t(fc)].legend;
  if (ctl == kCtlRes) return l.res[size_t(resolution_selected(v.s))];
  if (ctl == kCtlFps) {
    const int i = fps_selected(v);
    return l.fps[size_t(i < 0 ? 0 : i)];
  }
  if (ctl == kCtlReplayMinutes) return l.replay_minutes[size_t(replay_minutes_selected(v))];
  if (ctl == kCtlReplayMode) return l.replay_mode[size_t(v.s.replay_mode)];
  if (ctl == kCtlReplayList) {
    const int i = v.replay_sel - v.replay_top;
    return i >= 0 && i < kReplayListRows ? l.replay_rows[size_t(i)].row : l.replay_list_body;
  }
  if (ctl >= kCtlKey0 && ctl < kCtlKey0 + kHotkeyActionCount) return l.key_box[size_t(ctl - kCtlKey0)];
  if (ctl >= kCtlSound0 && ctl <= kCtlSoundLast) return l.sound[size_t(ctl - kCtlSound0)];
  switch (ctl) {
    case kCtlDrawing: return l.drawing;
    case kCtlReplay: return l.replay;
    case kCtlReplayMinus: return l.replay_step_minus;
    case kCtlReplayPlus: return l.replay_step_plus;
    case kCtlReplayMic: return l.replay_mic;
    case kCtlReplayCamera: return l.replay_camera;
    case kCtlReplayRefresh: return l.replay_refresh;
    case kCtlReplayAdd: return l.replay_add;
    case kCtlMic: return l.mic;
    case kCtlMicTest: return l.mic_test;
    case kCtlMicDevice: return l.mic_device;
    case kCtlNoise: return l.noise;
    case kCtlListen: return l.listen;
    case kCtlAppSound: return l.app_sound;
    case kCtlPicker: return l.picker;
    case kCtlSysSound: return l.sys_sound;
    case kCtlSeparateTracks: return l.separate;
    case kCtlCamera: return l.camera;
    case kCtlCameraDevice: return l.camera_device;
    case kCtlCameraRes: return l.camera_res;
    case kCtlCameraTest: return l.camera_test;
    case kCtlCameraAspect: return l.camera_aspect[size_t(v.s.camera_aspect)];
    case kCtlCameraSize: return l.camera_size[size_t(v.s.camera_size)];
    case kCtlCameraPos: return l.camera_pos;
    case kCtlCameraOnScreen: return l.camera_on_screen;
    case kCtlTheme: return l.theme[size_t(v.s.theme)];
    case kCtlChange: return l.change;
    case kCtlAutostart: return l.autostart;
    case kCtlSkipIntro: return l.skip_intro;
    case kCtlBitrate: return l.bitrate;
    case kCtlAdvanced: return l.advanced;
    case kCtlEncoder: return l.encoder;
  }
  return l.title;
}

void paint_settings(Gfx& g, const SettingsView& v, const ViewMetrics& m) {
  const Palette pal = palette_for(v.s.theme);
  const SettingsLayout& l = v.layout;
  const float sc = m.scale;
  const int W = m.S(kSettingsW), bd = m.S(2);
  const TextStyle body{14.0f * sc, false, TextStyle::Left}, bold{14.0f * sc, true, TextStyle::Left};
  const TextStyle tag_st{12.0f * sc, true, TextStyle::Left};
  auto inset = [&](RectI r) { return RectI{r.l + m.S(4), r.t, r.r, r.b}; };

  g.fill({0, 0, W, m.client_h}, pal.base);

  // Backdrop: the art dithered in base and dither (never highlight) under the title strip, fixed while the content
  // scrolls, in one-design-px cells (about the tone map's own resolution across the window). Every label and control
  // then gets a base plate, so text never sits on the art.
  if (const ToneMap* art = backdrop_art()) {
    const int top = m.title_bottom(), art_dot = std::max(1, m.S(1));
    const int cols = (W + art_dot - 1) / art_dot, rows = (m.client_h - top + art_dot - 1) / art_dot;
    g.cell_grid(0, top, art_dot, cols, rows, backdrop_cells(*art, cols, rows, kBackdropStrength), pal.base, pal.dither);
  }
  std::vector<Placed> ws = content_widgets(v, m);
  const int pad = m.S(2);
  auto plate = [&](RectI r) {
    if (r.w() > 0 && r.h() > 0) g.fill({r.l - pad, r.t - pad, r.r + pad, r.b + pad}, pal.base);  // none for folded cards
  };
  auto open = [&](int card) { return l.cards[size_t(card)].open; };
  plate(m.content(l.header));
  for (RectI r : {l.res_label, l.fps_label, l.bitrate_label, l.bitrate_info, l.camera_res_label, l.camera_aspect_label,
                  l.camera_size_label, l.camera_pos_label, l.theme_label, l.save_label, l.save_path,
                  l.replay_minutes_label, l.replay_estimate, l.replay_games_label, l.replay_list_body})
    plate(m.content(r));
  if (v.replay_custom && open(kCardReplay)) plate(m.content(l.replay_step_value));
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    plate(m.content(l.key_label[size_t(a)]));
    plate(m.content(l.key_dots[size_t(a)]));
  }
  for (int i = 0; i < kSoundSliderCount; ++i) {
    plate(m.content(l.sound_label[size_t(i)]));
    plate(m.content(l.sound_value[size_t(i)]));
  }
  if (v.advanced) plate(m.content(l.encoder_label));
  for (const Placed& p : ws) plate(p.w->rect);

  // Header: the Javil wordmark in the highlight colour, fading lower down as in the intro.
  {
    WordStyle st;
    st.fill_top = 1.0f;
    st.fill_bottom = 0.7f;
    const WordLayers wl = word_layers(javil_wordmark(), 1, st);
    std::vector<uint32_t> px(wl.px.size());
    for (size_t i = 0; i < wl.px.size(); ++i) px[i] = wl.px[i] == WordLayers::Fill ? bgra(pal.highlight) : 0u;
    const RectI h = m.content(l.header);
    g.pixels(1, wl.w, wl.h, px, float(h.l), float(h.t), sc);
  }

  // Cards. The legend reads "[-] TITLE" (open) or "[+] TITLE" (folded); it inverts under the pointer or the focus.
  for (int i = 0; i < kCardCount; ++i) {
    const SettingsCard& c = l.cards[size_t(i)];
    g.frame(m.content(c.frame), pal.highlight, bd);
    const RectI lg = m.content(c.legend);
    const bool lit = v.focus == fold_ctl(i) || (v.popup == PopupKind::None && v.hover == CtlRef{fold_ctl(i), 0});  // as a button: inverted on hover or focus
    g.fill(lg, lit ? pal.highlight : pal.base);
    g.text(std::wstring(c.open ? L"[-] " : L"[+] ") + std::wstring(c.title), inset(lg), lit ? pal.base : pal.highlight,
           bold);
  }
  if (open(kCardRecording)) {
    g.text(L"RESOLUTION", m.content(l.res_label), pal.highlight, body);
    g.text(L"FRAME RATE", m.content(l.fps_label), pal.highlight, body);
    g.text(L"BITRATE", m.content(l.bitrate_label), pal.highlight, body);
  }
  if (open(kCardCamera)) {
    g.text(L"RESOLUTION", m.content(l.camera_res_label), pal.highlight, body);
    g.text(L"ASPECT", m.content(l.camera_aspect_label), pal.highlight, body);
    g.text(L"SIZE", m.content(l.camera_size_label), pal.highlight, body);
    g.text(L"POSITION", m.content(l.camera_pos_label), pal.highlight, body);
  }
  for (int a = 0; a < kHotkeyActionCount && open(kCardKeybinds); ++a) {
    g.text(action_label(HotkeyAction(a)), m.content(l.key_label[size_t(a)]), pal.highlight, body);
    const size_t n = action_label(HotkeyAction(a)).size();  // label, a space, then dots up to the leader column
    const size_t dots = kKeyLeaderChars > n + 1 ? kKeyLeaderChars - n - 1 : 0;
    g.text(std::wstring(dots, L'.'), m.content(l.key_dots[size_t(a)]), pal.dither, body);
  }
  const std::wstring key_line = v.key_message.empty() ? keys_in_use_message(v.keys_in_use) : v.key_message;
  if (!key_line.empty() && open(kCardKeybinds)) {
    const RectI km = m.content(l.key_message);
    plate({km.l, km.t, std::min(km.r, km.l + g.measure(key_line, tag_st).w), km.b});
    g.text(key_line, km, pal.highlight, tag_st);
  }
  if (open(kCardRecording))
    g.text(bitrate_info_text(v.s.bitrate_mbps), m.content(l.bitrate_info), pal.highlight, {12.0f * sc, false, TextStyle::Left});
  if (open(kCardReplay)) {
    g.text(L"MINUTES", m.content(l.replay_minutes_label), pal.highlight, body);
    g.text(L"MODE", m.content(l.replay_mode_label), pal.highlight, body);
    g.text(L"GAMES", m.content(l.replay_games_label), v.s.replay_mode == ReplayMode::Desktop ? pal.dither : pal.highlight, body);
    if (v.replay_custom)
      g.text(std::to_wstring(clamp_replay_minutes(v.s.replay_minutes)), m.content(l.replay_step_value), pal.highlight,
             {14.0f * sc, true, TextStyle::Center});
    g.text(replay_estimate_text(v), m.content(l.replay_estimate), pal.highlight, {12.0f * sc, false, TextStyle::Right});
  }
  if (open(kCardReplay)) {
    const int n = int(v.replay_rows.size());
    const Rgb list_ink = v.s.replay_mode == ReplayMode::Desktop ? pal.dither : pal.highlight;
    if (n == 0) {
      g.text(L"NO GAMES SEEN YET. ADD ONE.", inset(m.content(l.replay_rows[0].name)), pal.dither, body);
    }
    for (int i = 0; i < kReplayListRows && v.replay_top + i < n; ++i) {
      const ReplayGameRow& r = v.replay_rows[size_t(v.replay_top + i)];
      const ReplayRowRects& rr = l.replay_rows[size_t(i)];
      const bool sel = v.focus == kCtlReplayList && v.replay_top + i == v.replay_sel;
      Rgb fg = list_ink;
      if (sel && v.s.replay_mode != ReplayMode::Desktop) {  // one highlight bar inside the list box, never outside it
        const RectI bar = m.content({rr.row.l, rr.row.t, l.replay_list_body.r, rr.row.b});
        g.fill(bar, pal.highlight);
        fg = pal.base;
      }
      g.text(device_label(r.name, l.replay_name_chars), inset(m.content(rr.name)), fg, body);
      g.text(std::wstring(game_source_label(r.source)), m.content(rr.source), fg, body);
    }
    if (n > kReplayListRows) {  // a thin scroll bar in the gap before [ X ]
      const RectI lb = l.replay_list_body;
      const int h = lb.h(), th = std::max(6, h * kReplayListRows / n);
      const int ty = lb.t + (h - th) * v.replay_top / (n - kReplayListRows);
      g.fill(m.content({lb.r - 3, lb.t, lb.r - 1, lb.b}), pal.dither);
      g.fill(m.content({lb.r - 3, ty, lb.r - 1, ty + th}), pal.highlight);
    }
  }
  if (open(kCardGeneral)) {
    g.text(L"THEME", m.content(l.theme_label), pal.highlight, body);
    g.text(L"SAVE TO", m.content(l.save_label), pal.highlight, body);
    g.text(elide_left(v.save_dir_shown, l.save_path_chars), inset(m.content(l.save_path)), pal.highlight, body);
  }
  if (open(kCardSounds)) {
    static constexpr const wchar_t* kSoundLabels[kSoundSliderCount] = {L"RECORD START", L"RECORD STOP", L"REPLAY SAVED",
                                                                       L"SCREENSHOT", L"GIF"};
    const TextStyle right{14.0f * sc, false, TextStyle::Right};
    for (int i = 0; i < kSoundSliderCount; ++i) {
      const int vol = sound_volume_for(v.s, sound_slider_sound(i));
      g.text(kSoundLabels[i], m.content(l.sound_label[size_t(i)]), pal.highlight, body);
      g.text(vol > 0 ? std::to_wstring(vol) : std::wstring(L"OFF"), m.content(l.sound_value[size_t(i)]), pal.highlight, right);
    }
  }
  if (open(kCardAudio)) paint_mic_meter(g, v, m, pal);
  if (open(kCardAudio)) paint_listen_status(g, v, m, pal);
  if (v.advanced) g.text(L"ENCODER", m.content(l.encoder_label), pal.highlight, body);
  if (v.saved_visible) {
    const RectI t = m.content(l.saved);
    g.fill(t, pal.highlight);
    TextStyle st = tag_st;
    st.align = TextStyle::Center;
    g.text(L"[ SAVED ]", t, pal.base, st);
  }

  // Controls; the focused one last so its outline sits on top of its neighbours.
  for (Placed& p : ws)
    if (!p.w->focus) p.w->paint(g, pal, sc);
  for (Placed& p : ws)
    if (p.w->focus) p.w->paint(g, pal, sc);
  for (int i = 0; i < kCardCount; ++i) {  // a focused legend has the same 2 px outline as any control
    if (v.focus != fold_ctl(i)) continue;
    const RectI lg = m.content(l.cards[size_t(i)].legend);
    const int o = m.S(4);
    g.frame({lg.l - o, lg.t - o, lg.r + o, lg.b + o}, pal.highlight, m.S(2));
  }
  if (v.popup == PopupKind::Position) paint_position_popup(g, v, m, pal);
  else if (v.popup == PopupKind::CameraTest) paint_camera_test(g, v, m, pal);
  else if (v.popup != PopupKind::None) make_popup(v, m).paint(g, pal, sc);

  // Fixed chrome over the scrolled content: the title strip and the window border.
  const RectI title = m.fixed(l.title);
  g.fill(title, pal.dither);
  TextStyle title_st = bold;
  title_st.align = TextStyle::Center;
  g.text(L"JAVIL SETTINGS", title, pal.base, title_st);
  close_button(v, m).paint(g, pal, sc);
  g.frame({0, 0, W, m.client_h}, pal.highlight, bd);
}

}  // namespace javil
