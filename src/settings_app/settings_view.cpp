#include "settings_app/settings_view.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/backdrop.h"
#include "core/dither.h"
#include "core/settings_model.h"
#include "core/wordmark.h"
#include "ui/resource_ids.h"
#include "ui/widgets.h"

namespace javil {
namespace {

// Share of the backdrop's darkest tone that is inked. Under 1, so even solid black areas of the art keep some base
// cells and read as dither rather than a flat block. Text never relies on it: labels and controls sit on base plates.
constexpr float kBackdropStrength = 0.9f;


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
  for (int i = 0; i < kQualityCount; ++i) {
    Radio& r = add<Radio>(out, {kCtlQuality, i}, m.content(l.quality[size_t(i)]));
    r.label = quality_label(Quality(i));
    r.selected = v.s.quality == Quality(i);
    r.focus = r.selected && v.focus == kCtlQuality;
  }
  auto check = [&](int ctl, RectI rect, const wchar_t* label, bool on) {
    Checkbox& c = add<Checkbox>(out, {ctl, 0}, m.content(rect));
    c.label = label;
    c.checked = on;
    c.focus = v.focus == ctl;
  };
  check(kCtlMic, l.mic, L"MICROPHONE", v.s.mic);
  Button& test = add<Button>(out, {kCtlMicTest, 0}, m.content(l.mic_test));
  test.label = v.mic_test == MicTestState::Opening || v.mic_test == MicTestState::Running ? L"STOP" : L"TEST";
  test.focus = v.focus == kCtlMicTest;
  check(kCtlAppSound, l.app_sound, L"APPLICATION SOUND", v.s.app_sound);
  Button& picker = add<Button>(out, {kCtlPicker, 0}, m.content(l.picker));
  picker.label = app_choice_label(v.s.app_exe, kPickerLabelChars);
  picker.focus = v.focus == kCtlPicker;
  picker.pressed = v.popup_open && !v.encoder_popup;
  check(kCtlSysSound, l.sys_sound, L"ALL SYSTEM SOUNDS", v.s.system_sound);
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
  check(kCtlChime, l.chime, L"SAVE CHIME", v.s.chime);
  if (v.s.chime) {
    Slider& sl = add<Slider>(out, {kCtlVolume, 0}, m.content(l.volume));
    sl.value = v.s.chime_volume;
    sl.focus = v.focus == kCtlVolume;
  }
  if (!v.advanced) {
    Button& adv = add<Button>(out, {kCtlAdvanced, 0}, m.content(l.advanced));
    adv.label = L"ADVANCED";
    adv.focus = v.focus == kCtlAdvanced;
  } else {
    Button& enc = add<Button>(out, {kCtlEncoder, 0}, m.content(l.encoder));
    enc.label = std::wstring(encoder_label(v.s.encoder));
    enc.focus = v.focus == kCtlEncoder;
    enc.pressed = v.popup_open && v.encoder_popup;
  }
  for (Placed& p : out) p.w->hover = !v.popup_open && p.ref == v.hover;
  return out;
}

ListPopup make_popup(const SettingsView& v, const ViewMetrics& m) {
  ListPopup lp;
  if (v.encoder_popup) {
    for (int i = 0; i < kEncoderCount; ++i) lp.rows.emplace_back(encoder_label(VideoEncoder(i)));
    lp.selected = int(v.s.encoder);
  } else {
    lp.rows = app_picker_rows(v.popup_apps);
    if (v.popup_apps.empty()) lp.note = kNoAppsNote;
    lp.selected = app_picker_selected(v.popup_apps, v.s.app_exe);
  }
  lp.rect = m.content(settings_popup(v).rect);
  lp.hover_row = v.popup_hover;
  return lp;
}

Button close_button(const SettingsView& v, const ViewMetrics& m) {
  Button b;
  b.rect = m.fixed(v.layout.close);
  b.label = L"X";
  b.primary = true;  // dither fill and bold base text, like the strip; inverts on hover
  b.hover = !v.popup_open && v.hover == CtlRef{kCtlClose, 0};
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

std::vector<int> focus_stops(const Settings& s, bool advanced) {
  std::vector<int> v;
  for (int c = kCtlRes; c <= kCtlVolume; ++c)
    if (c != kCtlVolume || s.chime) v.push_back(c);
  v.push_back(advanced ? kCtlEncoder : kCtlAdvanced);
  return v;
}

PopupPlacement settings_popup(const SettingsView& v) {
  if (v.encoder_popup) return encoder_popup(v.layout, kEncoderCount, kEncoderLabelChars);
  const std::vector<std::wstring> rows = app_picker_rows(v.popup_apps);
  size_t widest = 0;
  for (const auto& r : rows) widest = std::max(widest, r.size());
  int n = int(rows.size());
  if (v.popup_apps.empty()) {
    widest = std::max(widest, std::wstring_view(kNoAppsNote).size());
    ++n;
  }
  return list_popup_under(v.layout, v.layout.picker, n, widest);
}

int hit_popup(const SettingsView& v, const ViewMetrics& m, int x, int y) {
  const ListPopup lp = make_popup(v, m);
  if (!lp.contains(x, y)) return -2;
  return lp.hit_test(x, y, m.scale);
}

CtlRef hit_settings(const SettingsView& v, const ViewMetrics& m, int x, int y) {
  if (y < m.title_bottom()) {
    return close_button(v, m).contains(x, y) ? CtlRef{kCtlClose, 0} : CtlRef{};
  }
  if (y >= m.content_bottom()) return {};
  for (const Placed& p : content_widgets(v, m))
    if (p.w->contains(x, y)) return p.ref;
  return {};
}

RectI focus_rect(const SettingsView& v, int ctl) {
  const SettingsLayout& l = v.layout;
  if (ctl == kCtlRes) return l.res[size_t(resolution_selected(v.s))];
  if (ctl == kCtlFps) {
    const int i = fps_selected(v);
    return l.fps[size_t(i < 0 ? 0 : i)];
  }
  if (ctl == kCtlQuality) return l.quality[size_t(v.s.quality)];
  if (ctl >= kCtlKey0 && ctl < kCtlKey0 + kHotkeyActionCount) return l.key_box[size_t(ctl - kCtlKey0)];
  switch (ctl) {
    case kCtlMic: return l.mic;
    case kCtlMicTest: return l.mic_test;
    case kCtlAppSound: return l.app_sound;
    case kCtlPicker: return l.picker;
    case kCtlSysSound: return l.sys_sound;
    case kCtlTheme: return l.theme[size_t(v.s.theme)];
    case kCtlChange: return l.change;
    case kCtlAutostart: return l.autostart;
    case kCtlChime: return l.chime;
    case kCtlVolume: return l.volume;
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
  auto plate = [&](RectI r) { g.fill({r.l - pad, r.t - pad, r.r + pad, r.b + pad}, pal.base); };
  plate(m.content(l.header));
  for (RectI r : {l.res_label, l.fps_label, l.quality_label, l.theme_label, l.save_label, l.save_path}) plate(m.content(r));
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    plate(m.content(l.key_label[size_t(a)]));
    plate(m.content(l.key_dots[size_t(a)]));
  }
  if (v.s.chime) plate(m.content(l.volume_label));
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

  // Cards.
  for (const SettingsCard& c : l.cards) {
    g.frame(m.content(c.frame), pal.highlight, bd);
    const RectI lg = m.content(c.legend);
    g.fill(lg, pal.base);
    g.text(c.title, inset(lg), pal.highlight, bold);
  }
  g.text(L"RESOLUTION", m.content(l.res_label), pal.highlight, body);
  g.text(L"FRAME RATE", m.content(l.fps_label), pal.highlight, body);
  g.text(L"QUALITY", m.content(l.quality_label), pal.highlight, body);
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    g.text(action_label(HotkeyAction(a)), m.content(l.key_label[size_t(a)]), pal.highlight, body);
    const size_t n = action_label(HotkeyAction(a)).size();  // label, a space, then dots up to the leader column
    const size_t dots = kKeyLeaderChars > n + 1 ? kKeyLeaderChars - n - 1 : 0;
    g.text(std::wstring(dots, L'.'), m.content(l.key_dots[size_t(a)]), pal.dither, body);
  }
  const std::wstring key_line = v.key_message.empty() ? keys_in_use_message(v.keys_in_use) : v.key_message;
  if (!key_line.empty()) {
    const RectI km = m.content(l.key_message);
    plate({km.l, km.t, std::min(km.r, km.l + g.measure(key_line, tag_st).w), km.b});
    g.text(key_line, km, pal.highlight, tag_st);
  }
  g.text(L"THEME", m.content(l.theme_label), pal.highlight, body);
  g.text(L"SAVE TO", m.content(l.save_label), pal.highlight, body);
  g.text(elide_left(v.save_dir_shown, l.save_path_chars), inset(m.content(l.save_path)), pal.highlight, body);
  if (v.s.chime) g.text(L"VOLUME", m.content(l.volume_label), pal.highlight, body);
  paint_mic_meter(g, v, m, pal);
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
  if (v.popup_open) make_popup(v, m).paint(g, pal, sc);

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
