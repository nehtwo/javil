#pragma once
// What the painters of the Settings window share: the view, its colours, and text and controls at design places.
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "core/gabriel.h"
#include "settings_app/panel_view.h"
#include "ui/panel_widgets.h"

namespace javil::panel {

template <size_t N>
std::vector<RectI> placed(const std::array<RectI, N>& r, const Metrics& m) {
  std::vector<RectI> v;
  for (const RectI& x : r) v.push_back(m.at(x));
  return v;
}
inline std::vector<RectI> placed(const std::vector<RectI>& r, const Metrics& m) {
  std::vector<RectI> v;
  for (const RectI& x : r) v.push_back(m.at(x));
  return v;
}

template <class C>
RectI around(const C& r) {
  return r.empty() ? RectI{} : RectI{r.front().l, r.front().t, r.back().r, r.back().b};
}

// One paint: the view, where it goes and its colours.
struct PaintKit {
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
  // On the picture, at twice the usual size.
  void big_text(std::wstring_view s, RectI d) const {
    d.r = d.l + 2 * text_w(s.size());
    if (under(d, scr)) return;
    TextStyle big = pixel_style(sc);
    big.size_px *= 2;
    g.text(s, m.at(d), pc.screen_ink, big);
  }
  // NAME          VALUE
  void row(std::wstring_view name, std::wstring_view value, RectI d, Ink c) const {
    text(name, d, c);
    text(value, d, c, TextStyle::Right);
  }
  // Over a control that does nothing now.
  void grey(RectI d) const { grey(d, win); }
  void grey(RectI d, Ink c) const {
    if (!plates) g.shade(m.at(d), c.ground, 0.65f);
  }
  void check(int ctl, RectI d, std::wstring_view name, bool on) const {
    if (!under(d, win)) tick(g, m.at(d), name, on, state(ctl), win, sc);
  }
  void push(int ctl, RectI d, std::wstring_view name) const { push(ctl, d, name, win); }
  void push(int ctl, RectI d, std::wstring_view name, Ink c) const {
    if (!under(d, c)) button(g, m.at(d), name, state(ctl), c, sc);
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
};

}  // namespace javil::panel
