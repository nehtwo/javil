#include "settings_app/intro_view.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "core/dither.h"
#include "core/gabriel.h"
#include "core/intro_logic.h"
#include "core/pixelart.h"
#include "core/wordmark.h"

namespace javil {
namespace {

enum Slot { kSlotLogo = 101, kSlotScroll = 102, kSlotOnward = 103 };

int brightness(Rgb c) { return 2126 * c.r + 7152 * c.g + 722 * c.b; }

// The woodcut reads like the printed original: paper in the lighter of base and dither, ink in the darker.
Rgb paper_colour(const Palette& p) { return brightness(p.base) >= brightness(p.dither) ? p.base : p.dither; }
Rgb ink_colour(const Palette& p) { return brightness(p.base) >= brightness(p.dither) ? p.dither : p.base; }
// The scroll's parchment is the lightest colour, its outlines the darkest.
Rgb lightest(const Palette& p) { return brightness(p.highlight) >= brightness(p.base) ? p.highlight : p.base; }
Rgb darkest(const Palette& p) { return brightness(p.highlight) >= brightness(p.base) ? p.base : p.highlight; }

RectI centred(int cx, int cy, int w, int h) { return {cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h}; }

float scroll_progress(const IntroView& v) { return load_progress(v.ms); }

float hover_scale_of(const IntroView& v) { return scroll_scale(v.hover, v.pulse_ms, v.animate); }

// The scroll's bounds at full width and the current hover scale, in window px.
RectI scroll_bounds(const IntroView& v, const IntroGeometry& g) {
  const float s = hover_scale_of(v) * float(g.scroll_dot);
  const int w = int(std::lround(float(g.scroll_full_cells) * s));
  const int h = int(std::lround(float(g.scroll_h_cells + 2) * s));
  return centred(g.scroll_cx, g.scroll_cy, w, h);
}

std::vector<uint32_t> to_pixels(const std::vector<uint8_t>& idx, const Rgb (&colours)[4]) {
  std::vector<uint32_t> px(idx.size());
  for (size_t i = 0; i < idx.size(); ++i) px[i] = idx[i] ? bgra(colours[idx[i]]) : 0u;
  return px;
}

void paint_scroll(Gfx& gfx, const IntroView& v, const IntroGeometry& g, const Palette& pal) {
  const ScrollCells sc = scroll_cells(scroll_progress(v), g.scroll_full_cells, g.scroll_h_cells);
  const Rgb colours[4] = {pal.base, darkest(pal), pal.dither, lightest(pal)};
  const float s = hover_scale_of(v) * float(g.scroll_dot);
  // Anchored by the unrolled scroll's left end, so it opens to the right; scaled about the scroll's centre.
  const float left = float(g.scroll_cx) - float(g.scroll_full_cells) * s / 2.0f;
  const float top = float(g.scroll_cy) - float(sc.h) * s / 2.0f;
  gfx.pixels(kSlotScroll, sc.w, sc.h, to_pixels(sc.px, colours), left, top, s);

  // "Onward" dithers onto the parchment once it has fully unrolled.
  if (!intro_loaded(v)) return;
  const int64_t since = v.ms - kIntroLoadMs;
  const float reveal = v.animate ? ease_out(float(since) / float(kIntroOnwardMs)) : 1.0f;
  if (reveal <= 0.0f) return;
  const PixelWord& word = onward_word();
  const int ph = sc.parchment_b - sc.parchment_t;
  // Font pixels are drawn on the scroll's own cell grid: as many cells per font pixel as fit 64 % of the sheet.
  const float fit_h = float(ph) * 0.56f / float(word.rows);
  const float fit_w = float(sc.parchment_r - sc.parchment_l) * 0.70f / float(word.width());
  const float cells_per_px = std::min(fit_h, fit_w);
  WordStyle st;
  st.fill_top = st.fill_bottom = reveal;
  const WordLayers wl = word_layers(word, 1, st);
  std::vector<uint32_t> px(wl.px.size());
  for (size_t i = 0; i < wl.px.size(); ++i) px[i] = wl.px[i] == WordLayers::Fill ? bgra(darkest(pal)) : 0u;
  const float ws = s * cells_per_px;  // window px per font pixel
  const float pcx = left + float(sc.parchment_l + sc.parchment_r) * s / 2.0f;
  const float pcy = top + float(sc.parchment_t + sc.parchment_b) * s / 2.0f;
  gfx.pixels(kSlotOnward, wl.w, wl.h, px, pcx - float(wl.w) * ws / 2.0f, pcy - float(wl.h) * ws / 2.0f, ws);
}

void paint_quote(Gfx& gfx, const IntroView& v, const IntroGeometry& g, const Palette& pal) {
  const auto quotes = gabriel_quotes();
  if (quotes.empty()) return;
  const GabrielQuote& q = quotes[size_t(std::clamp(v.quote, 0, int(quotes.size()) - 1))];
  const RectI area = g.quote_area;
  const int pad = std::max(4, int(std::lround(10.0f * g.scale)));
  const RectI inner{area.l + pad, area.t + pad, area.r - pad, area.b - pad};
  // The largest size (down to 9 px) at which the quote and its reference fit the plate.
  float size = std::max(12.0f * g.scale, float(g.w) * 0.029f);
  TextStyle body{size, false, TextStyle::Center, true};
  TextStyle ref{size * 0.85f, true, TextStyle::Center, false};
  for (int i = 0; i < 16; ++i) {
    const Size t = gfx.measure_wrapped(q.text, body, inner.w());
    const Size r = gfx.measure(q.ref, ref);
    if (t.h + r.h + pad / 2 <= inner.h() || body.size_px <= 9.0f) break;
    body.size_px = std::max(9.0f, body.size_px * 0.92f);
    ref.size_px = body.size_px * 0.85f;
  }
  const Size t = gfx.measure_wrapped(q.text, body, inner.w());
  const Size r = gfx.measure(q.ref, ref);
  const int block = t.h + pad / 2 + r.h;
  const int top = inner.t + (inner.h() - block) / 2;
  // A dithered plate just around the text: the figures still show at its ragged edge.
  const RectI plate{area.l, std::max(area.t, top - pad), area.r, std::min(area.b, top + block + pad)};
  gfx.dither_cover(plate, pal.base, 0.97f, g.dot);
  gfx.dither_cover({plate.l, plate.t - 2 * g.dot, plate.r, plate.t}, pal.base, 0.5f, g.dot);
  gfx.dither_cover({plate.l, plate.b, plate.r, plate.b + 2 * g.dot}, pal.base, 0.5f, g.dot);
  // A light rule above and below frames it.
  gfx.dither_cover({plate.l, plate.t, plate.r, plate.t + g.dot}, pal.highlight, 0.75f, g.dot);
  gfx.dither_cover({plate.l, plate.b - g.dot, plate.r, plate.b}, pal.highlight, 0.75f, g.dot);
  gfx.text(q.text, {inner.l, top, inner.r, top + t.h}, pal.highlight, body);
  const std::wstring ref_line = L"— " + std::wstring(q.ref);
  gfx.text(ref_line, {inner.l, top + t.h + pad / 2, inner.r, top + block}, pal.highlight, ref);
  // A new quote dithers in.
  if (v.quote_ms < kIntroQuoteFadeMs && v.animate) {
    const float shown = ease_out(float(v.quote_ms) / float(kIntroQuoteFadeMs));
    gfx.dither_cover(inner, pal.base, 1.0f - shown, g.dot);
  }
}

void paint_logo(Gfx& gfx, const IntroGeometry& g, const Palette& pal) {
  WordStyle st;
  st.outline_px = g.logo_outline;
  st.fill_top = 1.0f;
  st.fill_bottom = 0.6f;
  st.edge_fill = 0.6f;
  st.dot = g.dot;
  st.origin_x = g.logo.l - g.logo_outline;
  st.origin_y = g.logo.t - g.logo_outline;
  const WordLayers wl = word_layers(javil_wordmark(), g.logo_unit, st);
  const Rgb colours[4] = {pal.base, pal.base, pal.highlight, pal.highlight};  // none, edge, fill
  gfx.pixels(kSlotLogo, wl.w, wl.h, to_pixels(wl.px, colours), float(g.logo.l - g.logo_outline),
             float(g.logo.t - g.logo_outline), 1.0f);
}

}  // namespace

IntroGeometry intro_geometry(int w, int h, float scale, const ToneMap* art) {
  IntroGeometry g;
  g.w = std::max(w, 1);
  g.h = std::max(h, 1);
  g.scale = scale;
  // About 450 dither cells across, whatever the window size: the banner's grain (3 px cells on 1357 px).
  g.dot = std::max(1, int(std::lround(float(g.w) / 452.0f)));
  g.art_cols = (g.w + g.dot - 1) / g.dot;
  g.art_rows = (g.h + g.dot - 1) / g.dot;
  if (art) g.art_cells = backdrop_cells(*art, g.art_cols, g.art_rows, 1.0f);

  const PixelWord& word = javil_wordmark();
  g.logo_unit = intro_logo_unit(g.w, word.width());
  g.logo_outline = std::max(1, int(std::lround(0.5f * float(g.logo_unit))));
  const int lw = word.width() * g.logo_unit, lh = word.rows * g.logo_unit;
  const int gap = int(std::lround(kIntroGap * float(g.h)));

  // The quote in the middle; the wordmark above it and the scroll below, a gap away.
  const int qw = int(std::lround(kQuoteWidth * float(g.w))), qh = int(std::lround(kQuoteHeight * float(g.h)));
  g.quote_area = centred(g.w / 2, int(std::lround(kQuoteCenterY * float(g.h))), qw, qh);
  g.logo = {g.w / 2 - lw / 2, g.quote_area.t - gap - lh, g.w / 2 - lw / 2 + lw, g.quote_area.t - gap};

  // The scroll is drawn on the art's own grain, so it carries as much detail as the picture.
  g.scroll_dot = g.dot;
  g.scroll_full_cells = std::max(24, int(std::lround(kScrollWidth * float(g.w) / float(g.scroll_dot))));
  g.scroll_h_cells = std::max(14, int(std::lround(kScrollHeight * float(g.h) / float(g.scroll_dot))));
  g.scroll_cx = g.w / 2;
  g.scroll_cy = g.quote_area.b + gap + g.scroll_h_cells * g.scroll_dot / 2;
  return g;
}

bool intro_loaded(const IntroView& v) { return v.ms >= kIntroLoadMs; }

bool hit_intro_scroll(const IntroView& v, const IntroGeometry& g, int x, int y) {
  if (!intro_loaded(v) || v.zooming) return false;
  const RectI r = scroll_bounds(v, g);
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

bool hit_intro_quote(const IntroView& v, const IntroGeometry& g, int x, int y) {
  if (v.zooming) return false;
  const RectI& r = g.quote_area;
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

bool intro_finished(const IntroView& v) {
  return v.zooming && v.zoom_ms >= kIntroZoomMs + kIntroHoldMs + kIntroOutMs;
}

void paint_intro(Gfx& gfx, const IntroView& v, const IntroGeometry& g) {
  const Palette pal = palette_for(v.theme);
  // While zooming, the picture moves down and leaves the top uncovered: that part is already the dissolve colour.
  gfx.fill({0, 0, g.w, g.h}, v.zooming ? pal.base : paper_colour(pal));

  // During the zoom the picture scales about the wordmark's centre while that centre travels to the window's.
  ZoomState z;
  const float lcx = float(g.logo.l + g.logo.r) / 2.0f, lcy = float(g.logo.t + g.logo.b) / 2.0f;
  if (v.zooming) {
    z = zoom_state(v.animate ? v.zoom_ms : kIntroZoomMs, zoom_end_scale(g.w, g.logo.w()));
    gfx.set_transform(z.scale, lcx, lcy, lcx + (float(g.w) / 2.0f - lcx) * z.travel,
                      lcy + (float(g.h) / 2.0f - lcy) * z.travel);
  }
  if (!g.art_cells.empty())
    gfx.cell_grid(0, 0, g.dot, g.art_cols, g.art_rows, g.art_cells, paper_colour(pal), ink_colour(pal));
  if (z.dissolve < 1.0f) {
    paint_quote(gfx, v, g, pal);
    paint_scroll(gfx, v, g, pal);
  }
  if (v.zooming) {
    gfx.reset_transform();
    gfx.dither_cover({0, 0, g.w, g.h}, pal.base, z.dissolve, g.dot);  // everything but the wordmark goes
    gfx.set_transform(z.scale, lcx, lcy, lcx + (float(g.w) / 2.0f - lcx) * z.travel,
                      lcy + (float(g.h) / 2.0f - lcy) * z.travel);
  }
  paint_logo(gfx, g, pal);
  gfx.reset_transform();
  if (v.zooming) {
    const int64_t out = v.zoom_ms - kIntroZoomMs - kIntroHoldMs;  // then the wordmark dissolves too
    if (out > 0) gfx.dither_cover({0, 0, g.w, g.h}, pal.base, float(out) / float(kIntroOutMs), g.dot);
  } else {
    gfx.frame({0, 0, g.w, g.h}, pal.highlight, std::max(1, int(std::lround(2.0f * g.scale))));
  }
}

}  // namespace javil
