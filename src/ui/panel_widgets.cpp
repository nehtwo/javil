#include "ui/panel_widgets.h"

#include <algorithm>
#include <cmath>

namespace javil::panel {
namespace {

Ink inverse(Ink c) { return {c.ink, c.ground}; }
RectI grow(RectI r, int by) { return {r.l - by, r.t - by, r.r + by, r.b + by}; }

// A 4 x 7 design px triangle centred in r.

}  // namespace

void arrow(Gfx& g, RectI r, bool left, Rgb c, float scale) {
  const int u = design_px(1, scale), x0 = (r.l + r.r - 4 * u) / 2, y0 = (r.t + r.b - 7 * u) / 2;
  for (int i = 0; i < 4; ++i) {
    const int x = x0 + (left ? 3 - i : i) * u;
    g.fill({x, y0 + i * u, x + u, y0 + (7 - i) * u}, c);
  }
}

int design_px(int v, float scale) {
  const int n = int(std::lround(double(v) * double(scale)));
  return v > 0 ? std::max(1, n) : n;
}

TextStyle pixel_style(float scale, TextStyle::Align align) {
  TextStyle st;
  st.size_px = 11.0f * scale;
  st.align = align;
  st.face = Face::Pixel;
  return st;
}

void plate(Gfx& g, RectI r, Ink c, float scale) {
  if (r.w() > 0 && r.h() > 0) g.fill(grow(r, design_px(2, scale)), c.ground);
}

void label(Gfx& g, std::wstring_view s, RectI r, Ink c, float scale, TextStyle::Align align) {
  g.text(s, r, c.ink, pixel_style(scale, align));
}

void focus_outline(Gfx& g, RectI r, Ink c, float scale, int gap) {
  const int u = design_px(1, scale);
  const RectI o = grow(r, design_px(gap, scale) + u);
  g.frame(o, c.ground, u);
  for (int x = o.l; x < o.r; x += 2 * u) {
    const int e = std::min(x + u, o.r);
    g.fill({x, o.t, e, o.t + u}, c.ink);
    g.fill({x, o.b - u, e, o.b}, c.ink);
  }
  for (int y = o.t; y < o.b; y += 2 * u) {
    const int e = std::min(y + u, o.b);
    g.fill({o.l, y, o.l + u, e}, c.ink);
    g.fill({o.r - u, y, o.r, e}, c.ink);
  }
}

void heading(Gfx& g, std::wstring_view s, RectI r, Ink c, float scale) {
  g.fill(r, c.ink);
  label(g, s, r, inverse(c), scale, TextStyle::Center);
}

void segments(Gfx& g, const std::vector<RectI>& r, const std::vector<std::wstring>& labels, int chosen, State st, Ink c,
              float scale) {
  if (r.empty()) return;
  const RectI all{r.front().l, r.front().t, r.back().r, r.back().b};
  const int u = design_px(1, scale);
  g.fill(all, c.ground);
  for (size_t i = 0; i < r.size() && i < labels.size(); ++i) {
    const bool inv = int(i) == chosen || (st.hover && int(i) == st.hover_part);
    if (inv) g.fill(r[i], c.ink);
    if (i) g.fill({r[i].l, r[i].t, r[i].l + u, r[i].b}, c.ink);
    label(g, labels[i], r[i], inv ? inverse(c) : c, scale, TextStyle::Center);
  }
  g.frame(all, c.ink, u);
  if (st.focus) focus_outline(g, all, c, scale);
}

void stepper(Gfx& g, RectI prev, RectI name, RectI next, std::wstring_view text, State st, Ink c, float scale) {
  const RectI all{prev.l, prev.t, next.r, next.b};
  g.fill(all, c.ground);
  const RectI part[3] = {name, prev, next};  // StepPart order
  for (int i = 0; i < 3; ++i) {
    const bool inv = st.hover && st.hover_part == i;
    if (inv) g.fill(part[i], c.ink);
    const Ink p = inv ? inverse(c) : c;
    if (i == 0) label(g, text, name, p, scale, TextStyle::Center);
    else arrow(g, part[i], i == 1, p.ink, scale);
  }
  g.frame(all, c.ink, design_px(1, scale));
  if (st.focus) focus_outline(g, all, c, scale);
}

void tick(Gfx& g, RectI r, std::wstring_view text, bool on, State st, Ink c, float scale) {
  const int u = design_px(1, scale), side = design_px(10, scale);
  const int t = r.t + design_px(2, scale);
  const RectI box{r.l, t, r.l + side, t + side};
  g.fill(box, c.ground);
  g.frame(box, c.ink, st.hover ? 2 * u : u);
  if (on) g.fill(grow(box, -2 * u), c.ink);
  if (on && st.hover) g.frame(grow(box, -2 * u), c.ground, u);  // the thicker border stays apart from the centre
  label(g, text, {r.l + design_px(16, scale), r.t, r.r, r.t + design_px(14, scale)}, c, scale);
  if (st.focus) focus_outline(g, r, c, scale);
}

namespace {
constexpr int kThumbW = 4;
int thumb_left(RectI r, double share, float scale) {
  return r.l + int(std::lround(share * (r.w() - design_px(kThumbW, scale))));
}
}  // namespace

void slider(Gfx& g, RectI r, int value, int lo, int hi, State st, Ink c, float scale) {
  const int u = design_px(1, scale), tw = design_px(kThumbW, scale), half = tw / 2;
  const int base = r.t + design_px(8, scale);
  const double share = hi > lo ? double(std::clamp(value, lo, hi) - lo) / (hi - lo) : 0.0;
  const int x = thumb_left(r, share, scale);
  g.fill({r.l + half, base, r.r - half, base + u}, c.ink);
  for (int i = 0; i <= 10; ++i) {
    const int tx = std::min(thumb_left(r, i / 10.0, scale) + half, r.r - half - u);
    g.fill({tx, base - design_px(3, scale), tx + u, base}, c.ink);
  }
  const RectI done{r.l + half, r.t + design_px(4, scale), x, base + u};
  if (done.w() > 0) {
    g.fill(done, c.ground);
    g.dither_cover(done, c.ink, 0.5f, u);
  }
  const int wide = st.hover ? u : 0;
  g.fill({std::max(r.l, x - wide), r.t, std::min(r.r, x + tw + wide), r.b}, c.ink);
  if (st.focus) focus_outline(g, r, c, scale);
}

int slider_value_at(RectI r, int x, int lo, int hi, int step, float scale) {
  const int half = design_px(kThumbW, scale) / 2;
  return slider_value_from_x(x, r.l + half, r.r - half, lo, hi, step);
}

void button(Gfx& g, RectI r, std::wstring_view text, State st, Ink c, float scale) {
  g.fill(r, st.hover ? c.ink : c.ground);
  g.frame(r, c.ink, design_px(1, scale));
  label(g, text, r, st.hover ? inverse(c) : c, scale, TextStyle::Center);
  if (st.focus) focus_outline(g, r, c, scale);
}

void key_box(Gfx& g, RectI r, std::wstring_view key, bool listening, bool caret, bool in_use, State st, Ink c, float scale) {
  const int u = design_px(1, scale);
  const bool inv = listening || st.hover;
  g.fill(r, inv ? c.ink : c.ground);
  if (in_use && !inv) {
    g.dither_cover(r, c.ink, 0.5f, u);
    const int half = int(std::lround(double(key.size()) * 3.5 * scale)) + design_px(3, scale), mid = (r.l + r.r) / 2;
    g.fill({std::max(r.l, mid - half), r.t, std::min(r.r, mid + half), r.b}, c.ground);
  }
  g.frame(r, c.ink, u);
  label(g, listening ? (caret ? L"PRESS KEYS_" : L"PRESS KEYS ") : key, r, inv ? inverse(c) : c, scale, TextStyle::Center);
  if (st.focus) focus_outline(g, r, c, scale, 0);
}

void swatch(Gfx& g, int slot, RectI r, Rgb light, Rgb dark, bool chosen, Ink c, float scale) {
  constexpr int kM = 3, w = kArchW + 2 * kM, h = kArchH + 2 * kM;
  std::vector<uint32_t> px(size_t(w * h), 0u);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const Arch a = arch_at(x - kM, y - kM);
      uint32_t& p = px[size_t(y * w + x)];
      if (a == Arch::Edge || (a == Arch::Ring && chosen)) p = bgra(c.ink);
      if (a == Arch::Glass) p = bgra(arch_glass_dark(x - kM, y - kM) ? dark : light);
    }
  g.pixels(slot, w, h, px, float(r.l) - kM * scale, float(r.t) - kM * scale, scale);
}

void close_cross(Gfx& g, int slot, int symbol, RectI r, State st, Ink c, float scale) {
  constexpr int kM = 2, n = kCross + 2 * kM;
  std::vector<uint32_t> px(size_t(n * n), 0u);
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const Cross a = cross_at(symbol, x - kM, y - kM);
      if (a == Cross::None) continue;
      px[size_t(y * n + x)] = bgra(a == Cross::Edge || (a == Cross::Fill && !st.hover) ? c.ink : c.ground);
    }
  g.pixels(slot, n, n, px, float(r.l) - kM * scale, float(r.t) - kM * scale, scale);
}

void meter(Gfx& g, RectI r, float level, Ink c, float scale) {
  const int u = design_px(1, scale);
  g.fill(r, c.ground);
  g.frame(r, c.ink, u);
  const RectI in = grow(r, -2 * u);
  const int seg = design_px(3, scale), pitch = design_px(5, scale), n = (in.w() + pitch - seg) / pitch;
  const int lit = int(std::lround(double(std::clamp(level, 0.0f, 1.0f)) * n));
  for (int i = 0; i < lit; ++i) g.fill({in.l + i * pitch, in.t, in.l + i * pitch + seg, in.b}, c.ink);
}

void fill_bar(Gfx& g, RectI r, float share, Ink c, float scale) {
  const int u = design_px(1, scale);
  g.fill(r, c.ground);
  g.frame(r, c.ink, u);
  const RectI in = grow(r, -2 * u);
  g.dither_cover(in, c.ink, 0.25f, u);
  const int x = in.l + int(std::lround(double(std::clamp(share, 0.0f, 1.0f)) * in.w()));
  if (x > in.l) g.fill({in.l, in.t, x, in.b}, c.ink);
}

void list(Gfx& g, RectI r, int row_h, const std::vector<std::wstring>& rows, int selected, int hover, int top,
          std::wstring_view note, Ink c, float scale) {
  const int u = design_px(1, scale), pad = design_px(5, scale);
  plate(g, r, c, scale);
  g.frame(r, c.ink, u);
  const int inv = list_inverted_row(selected, hover), n = int(rows.size()) + (note.empty() ? 0 : 1);
  int shown = 0;
  for (int i = top; i < n; ++i, ++shown) {
    const RectI row{r.l + u, r.t + u + shown * row_h, r.r - u, r.t + u + (shown + 1) * row_h};
    if (row.b > r.b) break;
    const RectI in{row.l + pad, row.t, row.r - pad, row.b};
    if (i == int(rows.size())) {
      g.fill({row.l, row.t, row.r, row.t + u}, c.ink);
      label(g, note, in, c, scale);
      break;
    }
    if (i == inv) g.fill(row, c.ink);
    label(g, rows[size_t(i)], in, i == inv ? inverse(c) : c, scale);
  }
  if (shown < n && shown > 0 && int(rows.size()) > shown) {  // more than fits: where the shown rows are
    const int h = r.h() - 2 * u, th = std::max(design_px(6, scale), h * shown / n);
    const int y = r.t + u + (h - th) * top / std::max(1, n - shown);
    g.fill({r.r - design_px(4, scale), r.t + u, r.r - u, r.b - u}, c.ground);
    g.fill({r.r - design_px(3, scale), y, r.r - u, y + th}, c.ink);
  }
}

}  // namespace javil::panel
