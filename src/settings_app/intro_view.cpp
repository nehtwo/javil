#include "settings_app/intro_view.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "core/dither.h"
#include "core/gabriel.h"
#include "core/intro_logic.h"
#include "core/pixelart.h"
#include "core/wordmark.h"
#include "settings_app/backdrop_art.h"

namespace javil {
namespace {

enum Slot { kSlotLogo = 101, kSlotTablet = 102, kSlotCarved = 104 };

int brightness(Rgb c) { return 2126 * c.r + 7152 * c.g + 722 * c.b; }

// The woodcut reads like the printed original: paper in the lighter of base and dither, ink in the darker.
Rgb paper_colour(const Palette& p) { return brightness(p.base) >= brightness(p.dither) ? p.base : p.dither; }
Rgb ink_colour(const Palette& p) { return brightness(p.base) >= brightness(p.dither) ? p.dither : p.base; }
// The six pictures': the theme's ground and ink in Settings, whichever is lighter as the paper; Blood's is its red.
Rgb plate_paper(ThemeId t) {
  const PanelColours c = panel_colours(t);
  if (t == ThemeId::Blood) return palette_for(t).dither;
  return brightness(c.ground) >= brightness(c.ink) ? c.ground : c.ink;
}
Rgb plate_ink(ThemeId t) {
  const PanelColours c = panel_colours(t);
  return brightness(c.ground) >= brightness(c.ink) ? c.ink : c.ground;
}

RectI centred(int cx, int cy, int w, int h) { return {cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h}; }

// The slab's place in cells of its own.
RectI tablet_place(const IntroGeometry& g) {
  return centred(g.tablet_cx / g.tablet_dot, g.tablet_cy / g.tablet_dot, g.tablet_cols, g.tablet_rows);
}

RectI tablet_bounds(const IntroGeometry& g) {
  const RectI c = tablet_place(g);
  return {c.l * g.tablet_dot, c.t * g.tablet_dot, c.r * g.tablet_dot, c.b * g.tablet_dot};
}

std::vector<uint32_t> to_pixels(const std::vector<uint8_t>& idx, const Rgb (&colours)[4]) {
  std::vector<uint32_t> px(idx.size());
  for (size_t i = 0; i < idx.size(); ++i) px[i] = idx[i] ? bgra(colours[idx[i]]) : 0u;
  return px;
}

// The share of the slab's words that has appeared: they follow once the loading is done.
float onward_shown(const IntroView& v) {
  if (v.ms < kIntroLoadMs) return 0.0f;
  return v.animate ? ease_out(float(v.ms - kIntroLoadMs) / float(kIntroOnwardMs)) : 1.0f;
}

// The Dust picture's slab, in the picture's own ink and paper.
void paint_tablet(Gfx& gfx, const IntroView& v, const IntroGeometry& g, const Palette& pal) {
  const RectI at = tablet_place(g);
  TabletLook look;
  look.progress = load_progress(v.ms);
  look.word = onward_shown(v);
  look.hover = v.hover;
  look.press = v.press;
  look.ox = at.l, look.oy = at.t;
  const TabletCells tc = tablet_cells(look, at.w(), at.h());
  const Rgb colours[4] = {pal.base, ink_colour(pal), paper_colour(pal), paper_colour(pal)};
  gfx.pixels(kSlotTablet, tc.w, tc.h, to_pixels(tc.px, colours), float(at.l * g.tablet_dot),
             float(at.t * g.tablet_dot), float(g.tablet_dot));
}

PlateView plate_view(const IntroView& v, const IntroGeometry& g) {
  PlateView p;
  p.s = v.animate ? double(v.ms) / 1000 : 1000.0;
  p.quote_s = v.animate ? double(v.quote_ms) / 1000 : 1e6;
  p.quote = v.quote;
  p.pointed = v.hover > 0.5f;
  p.light = v.light;
  p.light_x = float(v.light_x) / float(g.cell);
  p.light_y = float(v.light_y) / float(g.cell);
  if (v.zooming) p.out_s = double(v.zoom_ms) / 1000;
  return p;
}

// The wordmark cut into the stone, in the picture's own ink and cells.
void paint_carved_logo(Gfx& gfx, const IntroGeometry& g, const Palette& pal) {
  const CutCells& c = g.carved;
  if (c.px.empty()) return;
  std::vector<uint32_t> px(c.px.size());
  for (size_t i = 0; i < c.px.size(); ++i) px[i] = c.px[i] ? bgra(ink_colour(pal)) : 0u;
  gfx.pixels(kSlotCarved, c.w, c.h, px, float((g.logo.l / g.carved_dot - c.pad) * g.carved_dot),
             float((g.logo.t / g.carved_dot - c.pad) * g.carved_dot), float(g.carved_dot));
}

// `cover`: the share of it that has appeared.
void paint_logo(Gfx& gfx, const IntroGeometry& g, const Palette& pal, float cover) {
  WordStyle st;
  st.outline_px = g.logo_outline;
  st.fill_top = cover;
  st.fill_bottom = 0.6f * cover;
  st.edge_fill = 0.6f * cover;
  st.dot = g.dot;
  st.origin_x = g.logo.l - g.logo_outline;
  st.origin_y = g.logo.t - g.logo_outline;
  const WordLayers wl = word_layers(javil_wordmark(), g.logo_unit, st);
  const Rgb colours[4] = {pal.base, pal.base, pal.highlight, pal.highlight};  // none, edge, fill
  gfx.pixels(kSlotLogo, wl.w, wl.h, to_pixels(wl.px, colours), float(g.logo.l - g.logo_outline),
             float(g.logo.t - g.logo_outline), 1.0f);
}

}  // namespace

Size intro_size(Size work, float scale, IntroScene scene) {
  return scene == IntroScene::Dust ? intro_window_size(work, dot_size_px(scale)) : plate_window_size(work, scene);
}

IntroGeometry intro_geometry(int w, int h, float scale, const ToneMap* art, IntroScene scene) {
  IntroGeometry g;
  g.scene = scene;
  g.w = std::max(w, 1);
  g.h = std::max(h, 1);
  g.scale = scale;
  if (scene != IntroScene::Dust) {
    g.cell = plate_cell(g.w, scene);
    g.plate = std::make_shared<IntroPlate>(scene, (g.w + g.cell - 1) / g.cell, (g.h + g.cell - 1) / g.cell, art);
    return g;
  }
  g.dot = intro_dot(g.w);
  g.art_cols = (g.w + g.dot - 1) / g.dot;
  g.art_rows = (g.h + g.dot - 1) / g.dot;
  if (art) g.art_cells = backdrop_cells(*art, g.art_cols, g.art_rows, 1.0f);

  const PixelWord& word = javil_wordmark();
  g.logo_unit = intro_logo_unit(g.w, word.width(), kDustLogoWidth);
  g.logo_outline = std::max(1, int(std::lround(0.5f * float(g.logo_unit))));
  const int lw = word.width() * g.logo_unit, lh = word.rows * g.logo_unit;
  const IntroPlaces at = intro_places(g.h);
  g.logo = {g.w / 2 - lw / 2, at.logo_t, g.w / 2 - lw / 2 + lw, at.logo_t + lh};
  g.carved_dot = cut_word_dot(g.logo_unit, g.dot);
  g.carved = cut_word_cells(word, lw / g.carved_dot, lh / g.carved_dot, g.logo.l / g.carved_dot, g.logo.t / g.carved_dot);

  // The slab is drawn on the art's own grain, so it carries as much detail as the picture.
  g.tablet_dot = tablet_dot(g.w, g.dot);
  g.tablet_cols = std::max(24, int(std::lround(kDustTabletWidth * float(g.w) / float(g.tablet_dot))));
  g.tablet_rows = std::max(14, int(std::lround(kDustTabletHeight * float(g.h) / float(g.tablet_dot))));
  g.tablet_cx = int(std::lround(0.507f * float(g.w)));  // on the middle of the stone
  g.tablet_cy = at.tablet_t + g.tablet_rows * g.tablet_dot / 2;
  return g;
}

void move_intro_art(IntroGeometry& g, double seconds) {
  ArtMotion* a = g.plate ? backdrop_motion() : nullptr;
  if (!a) return;
  a->at(seconds);
  g.plate->move(*a);
}

bool intro_loaded(const IntroView& v, const IntroGeometry& g) { return v.ms >= kIntroLoadMs || (g.plate && !v.animate); }

bool hit_intro_button(const IntroView& v, const IntroGeometry& g, int x, int y) {
  if (!intro_loaded(v, g) || v.zooming) return false;
  const RectI r = g.plate ? g.plate->button() : tablet_bounds(g);
  if (g.plate) x /= g.cell, y /= g.cell;
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

bool hit_intro_quote(const IntroView& v, const IntroGeometry& g, int x, int y) {
  if (v.zooming || !g.plate || !intro_loaded(v, g)) return false;
  const RectI r = g.plate->words();
  x /= g.cell, y /= g.cell;
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

bool intro_finished(const IntroView& v, const IntroGeometry& g) {
  const int64_t over = g.plate ? std::llround(kPlateOut * 1000) : kIntroZoomMs + kIntroHoldMs + kIntroOutMs;
  return v.zooming && v.zoom_ms >= over;
}

void paint_intro(Gfx& gfx, const IntroView& v, const IntroGeometry& g) {
  if (g.plate) {
    const std::vector<uint8_t>& cells = g.plate->draw(plate_view(v, g));
    gfx.cell_grid(0, {0, 0, g.plate->cols() * g.cell, g.plate->rows() * g.cell}, g.plate->cols(), g.plate->rows(), cells,
                  plate_paper(v.theme), plate_ink(v.theme));
    return;
  }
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
    gfx.cell_grid(0, {0, 0, g.art_cols * g.dot, g.art_rows * g.dot}, g.art_cols, g.art_rows, g.art_cells,
                  paper_colour(pal), ink_colour(pal));
  if (z.dissolve < 1.0f) {
    paint_carved_logo(gfx, g, pal);
    paint_tablet(gfx, v, g, pal);
  }
  if (v.zooming) {
    gfx.reset_transform();
    gfx.dither_cover({0, 0, g.w, g.h}, pal.base, z.dissolve, g.dot);  // everything but the wordmark goes
    gfx.set_transform(z.scale, lcx, lcy, lcx + (float(g.w) / 2.0f - lcx) * z.travel,
                      lcy + (float(g.h) / 2.0f - lcy) * z.travel);
  }
  // The carved one goes with the stone as the plain one takes its place.
  const float cover = z.dissolve;
  if (cover > 0.0f) paint_logo(gfx, g, pal, cover);
  gfx.reset_transform();
  if (v.zooming) {
    const int64_t out = v.zoom_ms - kIntroZoomMs - kIntroHoldMs;  // then the wordmark dissolves too
    if (out > 0) gfx.dither_cover({0, 0, g.w, g.h}, pal.base, float(out) / float(kIntroOutMs), g.dot);
  } else {
    gfx.frame({0, 0, g.w, g.h}, pal.highlight, std::max(1, int(std::lround(2.0f * g.scale))));
  }
}

}  // namespace javil
