#include "settings_app/panel_view.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/backdrop.h"
#include "core/dither.h"
#include "core/format.h"
#include "core/gabriel.h"
#include "core/replay_logic.h"
#include "core/wordmark.h"
#include "settings_app/backdrop_art.h"
#include "ui/panel_widgets.h"

namespace javil::panel {
namespace {

constexpr int kPreviewW = 240, kPreviewH = 135;  // the corner popup's screen (design px)
constexpr int kTestLineH = 16;                    // the TEST popup's status line
constexpr int kCameraSlot = 0;                    // Gfx::video_frame slot (one popup at a time)
constexpr int kWordSlot = 1, kTrimSlot = 2, kSwatchSlot = 10, kCrossSlot = 20;  // Gfx::pixels slots
constexpr int kGroundGrid = 0, kScreenGrid = 1, kDotGrid = 2;  // Gfx::cell_grid slots
constexpr RectI kGround{1, 1, kW - 1, kH - 1};

template <size_t N>
std::vector<RectI> placed(const std::array<RectI, N>& r, const Metrics& m) {
  std::vector<RectI> v;
  for (const RectI& x : r) v.push_back(m.at(x));
  return v;
}
std::vector<RectI> placed(const std::vector<RectI>& r, const Metrics& m) {
  std::vector<RectI> v;
  for (const RectI& x : r) v.push_back(m.at(x));
  return v;
}

template <class C>
RectI around(const C& r) {
  return r.empty() ? RectI{} : RectI{r.front().l, r.front().t, r.back().r, r.back().b};
}

double luma(Rgb c) { return 0.3 * c.r + 0.59 * c.g + 0.11 * c.b; }

// The picture's cells under `r` (design px), kept: they depend only on which of the two colours is the lighter.
const std::vector<uint8_t>& picture(RectI r, bool light_ground, int which) {
  static std::vector<uint8_t> kept[2][2];
  std::vector<uint8_t>& v = kept[which][light_ground];
  if (v.empty())
    if (const ToneMap* art = backdrop_art()) v = art_cells(*art, r.l - 1, r.t - 1, r.w(), r.h(), light_ground);
  return v;
}

void paint_picture(Gfx& g, const Metrics& m, RectI r, Rgb ground, Rgb ink, Rgb art, int grid) {
  const auto& cells = picture(r, luma(ground) > luma(ink), grid);
  if (cells.empty()) g.fill(m.at(r), ground);
  else g.cell_grid(grid, m.at(r), r.w(), r.h(), cells, ground, art);
}

std::wstring mic_choice(const View& v) {
  return v.s.mic_device.empty() || v.mic_name.empty() ? kDefaultMicrophone : device_label(v.mic_name, kDeviceChars);
}
std::wstring camera_choice(const Settings& s) {
  return s.camera_device.empty() || s.camera_name.empty() ? L"FIRST CAMERA" : device_label(s.camera_name, kDeviceChars);
}
const wchar_t* mode_name(ReplayMode m) {
  return m == ReplayMode::Games ? L"GAMES" : m == ReplayMode::Desktop ? L"DESKTOP" : L"AUTO";
}
uint64_t replay_bytes(const View& v) {
  return replay_estimate_bytes(v.s.bitrate_mbps, clamp_replay_minutes(v.s.replay_minutes),
                               sound_track_count(v.s, true));
}
int chosen_fps(const View& v) {
  const auto it = std::find(v.fps_values.begin(), v.fps_values.end(), v.s.fps);
  return it == v.fps_values.end() ? -1 : int(it - v.fps_values.begin());
}
bool games_shown(const View& v) { return replay_follows_games(v.s.replay_mode); }

RectI popup_anchor(const View& v) {
  const Layout& l = v.layout;
  switch (v.popup) {
    case PopupKind::Resolution: return l.res.all;
    case PopupKind::App: return l.picker;
    case PopupKind::MicDevice: return l.mic_device.all;
    case PopupKind::Camera: return l.camera_device.all;
    case PopupKind::CameraRes: return l.camera_res.all;
    case PopupKind::Position: return l.camera_pos.all;
    case PopupKind::CameraTest: return l.camera_test;
    case PopupKind::None: break;
  }
  return {};
}

// One paint: the view, where it goes and its colours.
struct Painter {
  Gfx& g;
  const View& v;
  const Metrics& m;
  bool plates;  // the first pass: only the ground under things, so no plate covers part of a neighbour
  const PanelColours pc = panel_colours(v.s.theme);
  const Ink win{pc.ground, pc.ink}, scr{pc.screen, pc.screen_ink};
  const float sc = m.scale;

  State state(int ctl) const {
    const bool on = v.popup == PopupKind::None && v.hover.ctl == ctl;
    return {on, v.focus_visible && v.focus == ctl, on ? v.hover.sub : -1};
  }
  // True on the first pass, which lays the plate; the second draws the thing itself.
  bool under(RectI d, Ink c) const {
    if (plates) plate(g, m.at(d), c, sc);
    return plates;
  }
  // Text on a plate of its own width.
  void text(std::wstring_view s, RectI d, Ink c, TextStyle::Align a = TextStyle::Left) const {
    const int w = text_w(s.size());
    if (a == TextStyle::Left && w < d.w()) d.r = d.l + w;
    if (a == TextStyle::Right && w < d.w()) d.l = d.r - w;
    if (!under(d, c)) label(g, s, m.at(d), c, sc, a);
  }
  // NAME          VALUE
  void row(std::wstring_view name, std::wstring_view value, RectI d, Ink c) const {
    text(name, d, c);
    text(value, d, c, TextStyle::Right);
  }
  void check(int ctl, RectI d, std::wstring_view name, bool on) const {
    if (!under(d, win)) tick(g, m.at(d), name, on, state(ctl), win, sc);
  }
  void push(int ctl, RectI d, std::wstring_view name) const {
    if (!under(d, win)) button(g, m.at(d), name, state(ctl), win, sc);
  }
  template <class C>
  void pick(int ctl, const C& d, const std::vector<std::wstring>& names, int chosen) const {
    if (!under(around(d), win)) segments(g, placed(d, m), names, chosen, state(ctl), win, sc);
  }
  void step(int ctl, const StepperRects& d, std::wstring_view name) const {
    if (!under(d.all, win)) stepper(g, m.at(d.prev), m.at(d.name), m.at(d.next), name, state(ctl), win, sc);
  }
  void slide(int ctl, RectI d, int value, int lo, int hi) const {
    if (!under(d, win)) slider(g, m.at(d), value, lo, hi, state(ctl), win, sc);
  }

  void picture_and_frames() const;
  void trim(RectI r) const;
  void header() const;
  void screen() const;
  void strip() const;
  void capture_page() const;
  void replay_page() const;
  void popup() const;
  bool camera_frame(RectI dst) const;
  void camera_message_in(RectI area) const;
  void corner_popup() const;
  void camera_test() const;
};

void Painter::picture_and_frames() const {
  const Layout& l = v.layout;
  g.fill(m.at({0, 0, kW, kH}), pc.ground);
  paint_picture(g, m, kGround, pc.ground, pc.ink, pc.art, kGroundGrid);
  paint_picture(g, m, l.screen, pc.screen, pc.screen_ink, pc.screen_art, kScreenGrid);
  trim({l.screen.l - 3, l.screen.t - 3, l.screen.r + 3, l.screen.b + 3});
  const int u = design_px(1, sc);
  for (int inset : {0, 7, 10}) g.frame(m.at({inset, inset, kW - inset, kH - inset}), pc.ink, u);
  for (RectI r : l.rules) {
    RectI p = m.at(r);
    if (r.w() == 1) p.r = p.l + u;
    else p.b = p.t + u;
    g.fill(p, pc.ink);
  }
}

// The picture's border, over its edge: four strips as deep as the corner squares, sampled on the window's own pixels and
// mirrored, so that at any scale they meet without a gap and opposite sides match.
void Painter::trim(RectI r) const {
  // The band takes whichever of the picture's two colours stands out from the window's ground.
  const bool inked = contrast_ratio(pc.screen_ink, pc.ground) > contrast_ratio(pc.screen, pc.ground);
  const Rgb band = inked ? pc.screen_ink : pc.screen, mark = inked ? pc.screen : pc.screen_ink;
  const RectI d = m.at(r);
  const int w = d.w(), h = d.h(), k = std::min({design_px(kTrimCorner, sc) + 1, w / 2, h / 2});
  auto col = [&](int x) { return std::min(x, w - 1 - x) * r.w() / w; };
  auto row = [&](int y) { return std::min(y, h - 1 - y) * r.h() / h; };
  const RectI strips[4] = {{0, 0, w, k}, {0, h - k, w, h}, {0, k, k, h - k}, {w - k, k, w, h - k}};
  for (int i = 0; i < 4; ++i) {
    const RectI s = strips[i];
    if (s.w() <= 0 || s.h() <= 0) continue;
    std::vector<uint32_t> px;
    px.reserve(size_t(s.w()) * size_t(s.h()));
    for (int y = s.t; y < s.b; ++y)
      for (int x = s.l; x < s.r; ++x) {
        const Trim t = trim_at(col(x), row(y), r.w(), r.h());
        px.push_back(t == Trim::None ? 0u : bgra(t == Trim::Band ? band : t == Trim::Mark ? mark : pc.screen_ink));
      }
    g.pixels(kTrimSlot + i, s.w(), s.h(), px, float(d.l + s.l), float(d.t + s.t), 1.0f);
  }
}

void Painter::header() const {
  const Layout& l = v.layout;
  const RectI swatches = around(l.theme);
  if (plates) {
    plate(g, m.at({l.wordmark.l, l.wordmark.t, l.wordmark.r, l.wordmark.b - 2}), win, sc);
    g.fill(m.at({swatches.l - 4, swatches.t - 4, swatches.r + 4, swatches.b + 4}), pc.ground);
  } else {  // the letters fade lower down, as in the intro
    WordStyle st;
    st.fill_top = 1.0f;
    st.fill_bottom = 0.7f;
    const WordLayers wl = word_layers(javil_wordmark(), 1, st);
    std::vector<uint32_t> px(wl.px.size());
    for (size_t i = 0; i < wl.px.size(); ++i) px[i] = wl.px[i] == WordLayers::Fill ? bgra(pc.ink) : 0u;
    const RectI w = m.at(l.wordmark);
    g.pixels(kWordSlot, wl.w, wl.h, px, float(w.l), float(w.t), sc);
  }
  const auto said = wrap_words(std::wstring(header_line(v.header_line)), size_t(l.tagline.w() / text_w(1)));
  RectI at = l.tagline;
  if (said.size() == 1) at.t += at.h() / 2, at.b = at.t + l.tagline.h();  // one line sits half way down
  for (const std::wstring& s : said) {
    text(s, at, win);
    at.t = at.b;
    at.b += l.tagline.h();
  }
  pick(kCtlPage, l.pages, {L"CAPTURE", L"REPLAY + KEYS"}, int(v.page));

  const State ts = state(kCtlTheme);
  const ThemeId named = ts.hover ? theme_in_order(ts.hover_part) : v.s.theme;
  text(theme_label(named), l.theme_name, win, TextStyle::Right);
  for (int i = 0; i < kThemeCount && !plates; ++i) {
    const PanelColours c = panel_colours(theme_in_order(i));
    swatch(g, kSwatchSlot + i, m.at(l.theme[size_t(i)]), c.swatch_light, c.swatch_dark, theme_in_order(i) == v.s.theme, win,
           sc);
  }
  if (ts.focus && !plates) focus_outline(g, m.at(swatches), win, sc, 3);
  if (!plates) close_cross(g, kCrossSlot, m.at(l.close), state(kCtlClose), win, sc);
}

void Painter::screen() const {
  const Layout& l = v.layout;
  g.frame(m.at(l.stage), pc.screen_ink, design_px(1, sc));
  if (v.saved_visible) text(L"SETTINGS SAVED", l.saved, scr);

  {
    const std::wstring fps = std::to_wstring(v.s.fps) + L" FPS";
    const RectI d{l.ro_fps.l, l.ro_fps.t, l.ro_fps.l + 2 * text_w(fps.size()), l.ro_fps.b};
    under(d, scr);
    TextStyle big = pixel_style(sc);
    big.size_px *= 2;
    g.text(fps, m.at(d), pc.screen_ink, big);
  }
  row(L"PICTURE", resolution_text(v.s.resolution), l.ro_row[0], scr);
  row(L"BITRATE", std::to_wstring(v.s.bitrate_mbps) + L" MBPS", l.ro_row[1], scr);
  row(L"A MINUTE", std::to_wstring(bitrate_mb_per_minute(v.s.bitrate_mbps, sound_track_count(v.s, false))) + L" MB",
      l.ro_row[2], scr);
  const std::pair<bool, const wchar_t*> on[5] = {{v.s.mic, L"MIC"},
                                                 {v.s.app_sound, L"APP SOUND"},
                                                 {v.s.system_sound, L"SYSTEM"},
                                                 {v.s.camera, L"WEBCAM"},
                                                 {v.s.replay, L"REPLAY"}};
  for (size_t i = 0; i < 5; ++i) text(std::wstring(on[i].first ? L"ON   " : L"OFF  ") + on[i].second, l.ro_state[i], scr);

  const bool running = mic_running(v);
  row(L"MIC LEVEL", mic_level_text(v.s.mic || running, running, v.mic_level), l.mic_level, scr);
  if (!under(l.meter, scr)) meter(g, m.at(l.meter), running ? v.mic_level : 0.0f, scr, sc);
  row(L"REPLAY", v.s.replay ? replay_size_text(replay_bytes(v)) : L"OFF", l.replay_disk, scr);
  if (!under(l.replay_bar, scr))
    fill_bar(g, m.at(l.replay_bar), v.s.replay ? float(clamp_replay_minutes(v.s.replay_minutes)) / 60.0f : 0.0f, scr, sc);

  std::wstring note(mic_test_message(v.mic_test));
  if (note.empty()) note = listen_status(v.listen, v.listen_left);
  RectI line{l.mic_message.l, l.mic_message.t, l.mic_message.r, l.mic_message.t + 14};
  for (const std::wstring& s : wrap_words(note, size_t(line.w() / 7))) {
    if (line.b > l.mic_message.b) break;
    text(s, line, scr);
    line.t += 14;
    line.b += 14;
  }
}

void Painter::strip() const {
  const Layout& l = v.layout;
  const int minutes = clamp_replay_minutes(v.s.replay_minutes);
  row(L"KEEPS", v.s.replay ? std::to_wstring(minutes) + L" MIN" : L"OFF", l.strip_left[0], win);
  row(L"ON DISK", v.s.replay ? replay_size_text(replay_bytes(v)) : L"OFF", l.strip_left[1], win);
  row(L"MODE", mode_name(v.s.replay_mode), l.strip_left[2], win);
  row(L"FILE", L"MP4", l.strip_right[0], win);
  row(L"ENCODER", v.s.encoder == VideoEncoder::Cpu ? L"CPU" : L"GPU", l.strip_right[1], win);
  row(L"SAVE", key_text(v.s.hotkeys[size_t(HotkeyAction::SaveReplay)], 12), l.strip_right[2], win);

  // An hour, a column a minute: the kept minutes are big dots, as many rows as the bitrate fills.
  const int w = l.dots.w(), h = l.dots.h();
  const std::vector<uint8_t> cells = replay_dots(w, h, minutes, v.s.replay ? replay_dot_rows(v.s.bitrate_mbps) : 0);
  if (under({l.dots.l, l.dots.t, l.dots.r, l.dots_scale.b}, win)) return;
  g.cell_grid(kDotGrid, m.at(l.dots), w, h, cells, pc.ground, pc.ink);
  // Each mark is centred under its own minute, but for the ends.
  const wchar_t* marks[7] = {L"-60 MIN", L"-50", L"-40", L"-30", L"-20", L"-10", L"NOW"};
  for (int i = 0; i < 7; ++i) {
    const int tw = text_w(std::wcslen(marks[i])), mid = l.dots.l + 5 + i * 80;
    const int x = i == 0 ? l.dots.l : i == 6 ? l.dots.r - tw : mid - tw / 2;
    label(g, marks[i], m.at({x, l.dots_scale.t, x + tw, l.dots_scale.b}), win, sc);
  }
}

void Painter::capture_page() const {
  const Layout& l = v.layout;
  const Settings& s = v.s;
  heading(g, L"RECORDING", m.at(l.recording_head), win, sc);
  text(L"RESOLUTION", l.res_label, win);
  step(kCtlRes, l.res, resolution_text(s.resolution));
  text(L"FRAME RATE", l.fps_label, win);
  std::vector<std::wstring> rates;
  for (int f : v.fps_values) rates.push_back(std::to_wstring(f));
  pick(kCtlFps, l.fps, rates, chosen_fps(v));
  row(L"BITRATE", std::to_wstring(s.bitrate_mbps) + L" MBPS", l.bitrate_label, win);
  slide(kCtlBitrate, l.bitrate, s.bitrate_mbps, kBitrateMinMbps, kBitrateMaxMbps);
  text(bitrate_band(s.bitrate_mbps), l.bitrate_band, win);
  check(kCtlDrawing, l.drawing, L"DRAWING WHILE REC.", s.drawing);
  text(L"ENCODER", l.encoder_label, win);
  pick(kCtlEncoder, l.encoder, {L"GPU", L"CPU"}, int(s.encoder));

  heading(g, L"AUDIO", m.at(l.audio_head), win, sc);
  check(kCtlMic, l.mic, L"MICROPHONE", s.mic);
  const bool testing = v.mic_test == MicTestState::Opening || v.mic_test == MicTestState::Running;
  push(kCtlMicTest, l.mic_test, testing && !listen_busy(v.listen) ? L"STOP" : L"TEST");
  step(kCtlMicDevice, l.mic_device, mic_choice(v));
  check(kCtlNoise, l.noise, L"NOISE SUPPR.", s.noise_suppression);
  push(kCtlListen, l.listen, listen_busy(v.listen) ? L"STOP" : L"LISTEN");
  check(kCtlAppSound, l.app_sound, L"APPLICATION SOUND", s.app_sound);
  push(kCtlPicker, l.picker, app_choices_label(s.app_exes, kPickerChars));
  check(kCtlSysSound, l.sys_sound, L"ALL SYSTEM SOUNDS", s.system_sound);
  check(kCtlSeparateTracks, l.separate, L"SEPARATE TRACKS", s.separate_tracks);

  heading(g, L"CAMERA", m.at(l.camera_head), win, sc);
  check(kCtlCamera, l.camera, L"WEBCAM", s.camera);
  push(kCtlCameraTest, l.camera_test, v.popup == PopupKind::CameraTest ? L"STOP" : L"TEST");
  step(kCtlCameraDevice, l.camera_device, camera_choice(s));
  text(L"RES.", l.camera_res_label, win);
  step(kCtlCameraRes, l.camera_res, camera_res_label(s.camera_w, s.camera_h));
  text(L"ASPECT", l.camera_aspect_label, win);
  std::vector<std::wstring> aspects, sizes;
  for (int i = 0; i < 3; ++i) {
    aspects.emplace_back(camera_aspect_label(CameraAspect(i)));
    sizes.emplace_back(camera_size_label(CameraSize(i)));
  }
  pick(kCtlCameraAspect, l.camera_aspect, aspects, int(s.camera_aspect));
  text(L"SIZE", l.camera_size_label, win);
  pick(kCtlCameraSize, l.camera_size, sizes, int(s.camera_size));
  step(kCtlCameraPos, l.camera_pos, camera_corner_label(s.camera_corner));
  check(kCtlCameraOnScreen, l.camera_on_screen, L"SHOW ME ON SCREEN", s.camera_on_screen);

  heading(g, L"GENERAL", m.at(l.general_head), win, sc);
  text(L"SAVE TO", l.save_label, win);
  push(kCtlChange, l.change, L"CHANGE");
  text(elide_left(v.save_dir_shown, kPathChars), l.save_path, win);
  check(kCtlAutostart, l.autostart, L"START WITH WINDOWS", s.start_with_windows);
  check(kCtlSkipIntro, l.skip_intro, L"SKIP INTRO", s.skip_intro);
  heading(g, L"SOUNDS", m.at(l.sounds_head), win, sc);
  constexpr const wchar_t* kSounds[kSoundSliderCount] = {L"RECORD START", L"RECORD STOP", L"REPLAY SAVED", L"SCREENSHOT", L"GIF"};
  for (int i = 0; i < kSoundSliderCount; ++i) {
    const int vol = sound_volume_for(s, sound_slider_sound(i));
    text(kSounds[i], l.sound_label[size_t(i)], win);
    slide(kCtlSound0 + i, l.sound[size_t(i)], vol, 0, 100);
    text(vol > 0 ? std::to_wstring(vol) : L"OFF", l.sound_value[size_t(i)], win, TextStyle::Right);
  }
}

void Painter::replay_page() const {
  const Layout& l = v.layout;
  const Settings& s = v.s;
  const int minutes = clamp_replay_minutes(s.replay_minutes);
  heading(g, L"INSTANT REPLAY", m.at(l.replay_head), win, sc);
  check(kCtlReplay, l.replay, L"INSTANT REPLAY", s.replay);
  row(L"KEEP THE LAST", std::to_wstring(minutes) + L" MIN", l.replay_minutes_label, win);
  pick(kCtlReplayMinutes, l.replay_minutes, {L"5", L"10", L"20", L"CUSTOM"}, replay_minutes_selected(v));
  slide(kCtlReplaySlider, l.replay_slider, minutes, kReplayMinMinutes, kReplayMaxMinutes);
  text(L"MODE", l.replay_mode_label, win);
  pick(kCtlReplayMode, l.replay_mode, {L"GAMES", L"DESKTOP", L"AUTO"}, int(s.replay_mode));
  check(kCtlReplayMic, l.replay_mic, L"MIC IN REPLAYS", s.replay_mic);
  check(kCtlReplayCamera, l.replay_camera, L"WEBCAM IN REPLAYS", s.replay_camera);
  text(replay_estimate_label(replay_bytes(v)), l.replay_estimate, win);

  heading(g, L"GAMES", m.at(l.games_head), win, sc);
  under(l.replay_list, win);
  g.frame(m.at(l.replay_list), pc.ink, design_px(1, sc));
  const int n = int(v.replay_rows.size()), u = design_px(1, sc);
  if (!games_shown(v)) {
    label(g, L"NOT USED IN DESKTOP MODE", m.at(l.replay_list), win, sc, TextStyle::Center);
  } else {
    push(kCtlReplayRefresh, l.replay_refresh, L"REFRESH");
    push(kCtlReplayAdd, l.replay_add, L"ADD GAME");
    if (n == 0) label(g, L"NO GAMES SEEN YET. ADD ONE.", m.at(l.replay_list), win, sc, TextStyle::Center);
    for (int i = 0; i < kReplayRows && v.replay_top + i < n; ++i) {
      const ReplayGameRow& r = v.replay_rows[size_t(v.replay_top + i)];
      const GameRowRects& d = l.replay_rows[size_t(i)];
      const bool sel = v.focus_visible && v.focus == kCtlReplayList && v.replay_top + i == v.replay_sel;
      const Ink c = sel ? Ink{pc.ink, pc.ground} : win;
      const RectI p = m.at(d.row);
      if (sel) g.fill(p, pc.ink);
      else
        for (int x = p.l; x < p.r; x += 2 * u) g.fill({x, p.b - u, std::min(x + u, p.r), p.b}, pc.ink);
      label(g, device_label(r.name, kGameNameChars), m.at(d.name), c, sc);
      label(g, game_source_label(r.source), m.at(d.source), c, sc, TextStyle::Right);
      State x = state(kCtlReplayRemove);
      x.hover = x.hover && x.hover_part == i;
      button(g, m.at(d.remove), L"X", x, win, sc);
    }
    if (n > kReplayRows) {
      const std::wstring where = std::to_wstring(v.replay_top + 1) + L"-" + std::to_wstring(v.replay_top + kReplayRows) +
                                 L" OF " + std::to_wstring(n);
      label(g, where, m.at(l.replay_note), win, sc, TextStyle::Right);
    }
  }

  heading(g, L"KEYBINDS", m.at(l.keys_head), win, sc);
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    const RectI box = l.key_box[size_t(a)], name = l.key_label[size_t(a)];
    const std::wstring_view what = action_label(HotkeyAction(a));
    if (under({name.l, name.t, box.r, name.b}, win)) continue;
    const bool taken = (v.keys_in_use & (1u << a)) != 0;
    if (taken) heading(g, what, m.at({name.l, name.t, name.l + text_w(what.size()), name.b}), win, sc);
    else label(g, what, m.at(name), win, sc);
    for (int x = name.l + text_w(what.size()) + 5; x < box.l - 4; x += 4)
      g.fill(m.at({x, name.t + 9, x + 1, name.t + 10}), pc.ink);
    key_box(g, m.at(box), key_text(v.s.hotkeys[size_t(a)], kKeyChars), v.listening == a, caret_visible_at(v.listen_ms, true),
            taken, state(kCtlKey0 + a), win, sc);
  }
  std::wstring note = v.key_message;
  if (note.empty() && v.listening >= 0) note = L"BACKSPACE CLEARS, ESC CANCELS";
  if (note.empty()) note = keys_in_use_message(v.keys_in_use);
  if (note.empty()) note = L"CLICK A KEY, THEN PRESS THE NEW ONE";
  RectI line{l.key_message.l, l.key_message.t, l.key_message.r, l.key_message.t + 14};
  for (const std::wstring& t : wrap_words(note, size_t(line.w() / 7))) {
    if (line.b > l.key_message.b) break;
    text(t, line, win);
    line.t += 14;
    line.b += 14;
  }
}

// The newest camera frame, cropped to the overlay's aspect. False when there is none to show.
bool Painter::camera_frame(RectI dst) const {
  const CameraFrame& f = v.camera_frame;
  if (v.camera_state != CameraState::Running || f.w <= 0 || f.h <= 0 || f.px.size() != size_t(f.w) * size_t(f.h))
    return false;
  g.video_frame(kCameraSlot, f.w, f.h, f.px, camera_crop({f.w, f.h}, v.s.camera_aspect), dst);
  return true;
}

// What went wrong with the camera, centred in `area` (design px).
void Painter::camera_message_in(RectI area) const {
  const std::wstring_view msg = camera_message(v.camera_state);
  if (msg.empty()) return;
  const int w = text_w(msg.size()), x = (area.l + area.r - w) / 2, y = (area.t + area.b) / 2 - 7;
  plate(g, m.at({x, y, x + w, y + 14}), win, sc);
  label(g, msg, m.at({x, y, x + w, y + 14}), win, sc);
}

// The corners: a dithered screen with the camera where it would sit (the hovered row's corner, else the saved one),
// then the four rows.
void Painter::corner_popup() const {
  const RectI p = popup_of(v).rect;
  const RectI sd{p.l + 1, p.t + 1, p.l + 1 + kPreviewW, p.t + 1 + kPreviewH};
  plate(g, m.at(p), win, sc);
  list(g, m.at({p.l, sd.b - 1, p.r, p.b}), m.S(kPopupRow), v.popup_rows, v.popup_selected, v.popup_hover, v.popup_top,
       v.popup_note, win, sc);
  g.fill(m.at(sd), pc.ground);
  g.dither_cover(m.at(sd), pc.ink, 0.5f, design_px(1, sc));
  const CameraCorner c = v.popup_hover >= 0 ? CameraCorner(std::clamp(v.popup_hover, 0, 3)) : v.s.camera_corner;
  const RectI cr = camera_rect({sd.w(), sd.h()}, v.s.camera_aspect, v.s.camera_size, c);
  if (cr.w() > 0 && cr.h() > 0) {
    const RectI cam = m.at({sd.l + cr.l, sd.t + cr.t, sd.l + cr.r, sd.t + cr.b});
    if (!camera_frame(cam)) {
      g.fill(cam, pc.ground);
      g.frame(cam, pc.ink, design_px(1, sc));
    }
  }
  camera_message_in(sd);
  g.frame(m.at(p), pc.ink, design_px(1, sc));
}

// TEST: the frame cropped to the overlay's aspect, then the capture size and rate once it streams.
void Painter::camera_test() const {
  const RectI t = popup_of(v).rect;
  const RectI img{t.l + 1, t.t + 1, t.r - 1, t.b - 1 - kTestLineH};
  plate(g, m.at(t), win, sc);
  if (!camera_frame(m.at(img))) g.dither_cover(m.at(img), pc.ink, 0.5f, design_px(1, sc));
  camera_message_in(img);
  if (v.camera_state == CameraState::Running && v.camera_mode.w > 0)
    label(g, camera_test_line(v.camera_mode.w, v.camera_mode.h, v.camera_mode.fps), m.at({img.l, img.b, img.r, t.b - 1}), win,
          sc, TextStyle::Center);
  g.frame(m.at(t), pc.ink, design_px(1, sc));
}

void Painter::popup() const {
  if (v.popup == PopupKind::None) return;
  if (v.popup == PopupKind::Position) return corner_popup();
  if (v.popup == PopupKind::CameraTest) return camera_test();
  list(g, m.at(popup_of(v).rect), m.S(kPopupRow), v.popup_rows, v.popup_selected, v.popup_hover, v.popup_top, v.popup_note,
       win, sc);
}

}  // namespace

int Metrics::S(int v) const { return int(std::lround(double(v) * double(scale))); }
RectI Metrics::fixed(RectI r) const { return {S(r.l), S(r.t), S(r.r), S(r.b)}; }
RectI Metrics::at(RectI r) const {
  const int up = S(scroll);
  return {S(r.l), S(r.t) - up, S(r.r), S(r.b) - up};
}

void relayout(View& v) {
  std::array<size_t, kHotkeyActionCount> chars{};
  for (size_t i = 0; i < chars.size(); ++i) chars[i] = key_text(v.s.hotkeys[i], kKeyChars).size();
  v.layout = layout(v.page, v.fps_values, chars);
}

bool mic_running(const View& v) { return v.mic_test == MicTestState::Running; }

std::vector<int> stops_of(const View& v) { return focus_stops(v.page, !v.replay_rows.empty(), v.s.replay_mode); }

int replay_minutes_selected(const View& v) {
  if (v.replay_custom || !is_replay_preset(v.s.replay_minutes)) return 3;
  for (int i = 0; i < 3; ++i)
    if (kReplayPresets[i] == v.s.replay_minutes) return i;
  return 3;
}

void rebuild_replay_rows(View& v) {
  v.replay_rows = replay_game_rows(v.replay_rules, v.replay_seen, v.s.replay_games, v.s.replay_excluded);
  replay_select(v, 0);
}

void replay_select(View& v, int delta) {
  const ReplayListPos p = replay_list_select({v.replay_sel, v.replay_top}, int(v.replay_rows.size()), kReplayRows, delta);
  v.replay_sel = p.sel;
  v.replay_top = p.top;
}

void replay_scroll(View& v, int delta) {
  const ReplayListPos p = replay_list_scroll({v.replay_sel, v.replay_top}, int(v.replay_rows.size()), kReplayRows, delta);
  v.replay_sel = p.sel;
  v.replay_top = p.top;
}

Popup popup_of(const View& v) {
  if (v.popup == PopupKind::None) return {};
  if (v.popup == PopupKind::Position) return position_popup(v.layout);
  if (v.popup == PopupKind::CameraTest) return {camera_test_popup(v.layout, v.s.camera_aspect), 0};
  size_t widest = v.popup_note.size();
  for (const auto& r : v.popup_rows) widest = std::max(widest, r.size());
  return list_popup_under(v.layout, popup_anchor(v), int(v.popup_rows.size()) + (v.popup_note.empty() ? 0 : 1), widest);
}

int hit_popup(const View& v, const Metrics& m, int x, int y) {
  const RectI d = popup_of(v).rect, r = m.at(d);
  if (x < r.l || x >= r.r || y < r.t || y >= r.b) return -2;
  if (v.popup == PopupKind::CameraTest) return -1;
  const int top = m.at({d.l, d.t + 1 + (v.popup == PopupKind::Position ? kPreviewH : 0), d.r, d.b}).t;
  if (y < top) return -1;
  const int i = v.popup_top + (y - top) / std::max(1, m.S(kPopupRow));
  return i < int(v.popup_rows.size()) ? i : -1;
}

CtlRef hit(const View& v, const Metrics& m, int x, int y) {
  const bool in_header = y < m.header_bottom();
  const int rows = std::clamp(int(v.replay_rows.size()) - v.replay_top, 0, kReplayRows);
  std::vector<CtlRect> on_screen;
  for (const CtlRect& c : control_rects(v.layout, rows, v.s.replay_mode))
    if ((c.rect.t < kHeaderBottom) == in_header)
      on_screen.push_back({c.ref, in_header ? m.fixed(c.rect) : m.at(c.rect)});
  return hit_control(on_screen, x, y);
}

RectI focus_rect(const View& v, int ctl) {
  if (ctl == kCtlReplayList) {
    const int i = v.replay_sel - v.replay_top;
    return i >= 0 && i < kReplayRows ? v.layout.replay_rows[size_t(i)].row : v.layout.replay_list;
  }
  RectI all{};
  for (const CtlRect& c : control_rects(v.layout, 0, v.s.replay_mode)) {
    if (c.ref.ctl != ctl) continue;
    if (all.w() == 0) all = c.rect;
    all = {std::min(all.l, c.rect.l), std::min(all.t, c.rect.t), std::max(all.r, c.rect.r), std::max(all.b, c.rect.b)};
  }
  return all;
}

void paint(Gfx& g, const View& v, const Metrics& m) {
  Painter{g, v, m, false}.picture_and_frames();
  for (bool plates : {true, false}) {
    const Painter p{g, v, m, plates};
    if (m.scroll == 0) p.header();
    p.screen();
    p.strip();
    if (v.page == Page::Capture) p.capture_page();
    else p.replay_page();
  }
  Painter{g, v, m, false}.popup();
  if (m.scroll > 0) {  // the header stays put over the scrolled rest
    const Metrics top{m.scale, m.client_h, 0};
    g.target()->PushAxisAlignedClip(D2D1::RectF(0, 0, float(m.S(kW)), float(m.header_bottom())), D2D1_ANTIALIAS_MODE_ALIASED);
    Painter{g, v, top, false}.picture_and_frames();
    for (bool plates : {true, false}) Painter{g, v, top, plates}.header();
    g.target()->PopAxisAlignedClip();
  }
}

}  // namespace javil::panel
