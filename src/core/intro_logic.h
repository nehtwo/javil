#pragma once
// The start-up intro's timing, layout and scroll drawing, free of any window or graphics API so it can be tested.
// The intro usually shows the whole Annunciation woodcut dithered in the theme's colours: the Javil wordmark in the arch,
// Gabriel's words over the figures, and a scroll that unrolls as a (pretend) loading bar. Clicking the unrolled
// scroll zooms to the wordmark while the rest dissolves to the base colour; then Settings opens.
// Once in 25 it is Death with his hourglass instead, leaning on a stone; the quote cut into it is part of the picture.
#include <cstdint>
#include <vector>

#include "core/resolution.h"

namespace javil {

inline constexpr int kIntroLoadMs = 2500;     // the scroll unrolls over this long
inline constexpr int kIntroPressMs = 130;     // the Dust picture's slab sinks when clicked
inline constexpr int kIntroOnwardMs = 450;    // "Onward" dithers in after that
inline constexpr int kIntroQuoteMs = 7000;    // a new quote this often
inline constexpr int kIntroQuoteFadeMs = 350; // a new quote dithers in
inline constexpr int kIntroZoomMs = 1600;     // zoom to the wordmark while the rest dissolves
inline constexpr int kIntroHoldMs = 650;      // the wordmark alone
inline constexpr int kIntroOutMs = 350;       // the wordmark dissolves, then Settings opens
inline constexpr int kIntroPulsePeriodMs = 1100;

// The art's aspect ratio (the source woodcut is 905 x 1280).
inline constexpr int kArtW = 905, kArtH = 1280;

// Where things sit, as shares of the art's width and height. The wordmark and the quote are in the arch over the
// figures, which move, and the scroll is at their feet.
inline constexpr float kLogoWidth = 0.66f;       // the wordmark's width at most
inline constexpr float kLogoBottom = 0.238f;
inline constexpr float kQuoteCenterY = 0.313f;
inline constexpr float kQuoteWidth = 0.80f;
inline constexpr float kQuoteHeight = 0.15f;     // the most the quote plate may take
inline constexpr float kScrollTop = 0.881f;
inline constexpr float kScrollWidth = 0.66f;     // the scroll unrolled, curls included
inline constexpr float kScrollHeight = 0.10f;

enum class IntroScene { Annunciation, Dust };
// The dither cells, in px, of a window this wide: about 450 across, the banner's grain. The Annunciation is too crowded
// for that and gets about one cell to a pixel of its map.
int intro_dot(int window_w);
int intro_art_dot(int window_w, IntroScene scene);
struct IntroPlaces {
  int logo_t = 0, scroll_t = 0;  // the scroll's, or the slab's
  RectI quote;                   // the plate's largest extent
};
IntroPlaces intro_places(int w, int h, int logo_h, IntroScene scene);
IntroScene next_intro_scene(uint32_t random);  // Dust for one in 25 values of `random`

// The same on the Dust picture, all on the face of the stone: the wordmark at its top, the picture's own quote under
// it and, at its foot, the slab.
inline constexpr float kDustLogoWidth = 0.50f;
inline constexpr float kDustLogoTop = 0.503f;
inline constexpr float kDustTabletTop = 0.869f;
inline constexpr float kDustTabletWidth = 0.565f;
inline constexpr float kDustTabletHeight = 0.088f;
inline constexpr int kTabletMinCells = 237;  // fewer across would leave less than a cell for a pixel of its words

float ease_in_out(float t);  // smoothstep-like, 0..1 -> 0..1
float ease_out(float t);     // cubic

// Pretend loading: 0 at 0 ms, 1 at kIntroLoadMs, eased, with two short pauses so it reads as work being done.
float load_progress(int64_t ms);

// The hover amount (0..1) moved toward 1 while hovered, toward 0 otherwise; settles in about a quarter second.
float approach_hover(float hover, bool hovered, int dt_ms);
// The scroll's scale for a hover amount: up to 8 % larger, plus a gentle pulse while hovered (none when
// animations are off).
float scroll_scale(float hover, int64_t pulse_ms, bool animate);

// Window size for a work area: as tall as 88 % of it (and as wide as 92 %), at the art's aspect ratio, in whole
// dither cells of `dot` px.
Size intro_window_size(Size work, int dot);

// Wordmark unit (px per font pixel) for an intro `width` px wide: as large as fits `share` of it, at least 1.
int intro_logo_unit(int width, int word_w, float share = kLogoWidth);

// The zoom after the click, at time t (0..kIntroZoomMs): scale about the wordmark's centre, and how far the
// centre has moved to the window's centre (0..1). The dissolve's coverage of the rest of the picture (0..1).
struct ZoomState {
  float scale = 1.0f;
  float travel = 0.0f;
  float dissolve = 0.0f;
};
ZoomState zoom_state(int64_t t, float end_scale);
// The end scale: the wordmark grows to 86 % of the window width (never smaller than it was).
float zoom_end_scale(int window_w, int logo_w);

// The scroll as a grid of cells: palette indices 0 transparent, 1 base (outlines), 2 dither (shading),
// 3 highlight (parchment). `full_w` is the unrolled width in cells (rollers included), `h` the roller height.
// At `progress` 0 the two rollers touch; at 1 the parchment spans full_w. Parchment and roller shading are
// dithered and leave some cells transparent so the art shows through.
struct ScrollCells {
  int w = 0, h = 0;
  int parchment_l = 0, parchment_r = 0;  // the visible parchment's columns [l, r)
  int parchment_t = 0, parchment_b = 0;  // its rows [t, b)
  std::vector<uint8_t> px;
};
// `compact`: for small scrolls (the screenshot toolbar's buttons and menus): narrower curls, a one-cell outline,
// a shallower edge band and gentler waves, so a little parchment is left to put things on.
ScrollCells scroll_cells(float progress, int full_w, int h, bool compact = false);
// The Dust picture's button, in place of the scroll: a slab carved from the stone itself, worn at the edges, that reads
// "Memento Mori". Cells: 0 the picture shows through, 1 ink, 2 bare stone.
struct TabletLook {
  float progress = 1.0f;  // carved so far, from left to right
  float word = 1.0f;      // the words, dithering in
  float hover = 0.0f;     // pointed at: it stands out further
  float press = 0.0f;     // 1: sunk into the stone
  int ox = 0, oy = 0;     // where it stands in the picture's cells, so that its dither lines up with theirs
};
struct TabletCells {
  int w = 0, h = 0;
  int word_l = 0, word_t = 0, word_w = 0, word_h = 0;
  std::vector<uint8_t> px;
};
TabletCells tablet_cells(const TabletLook& look, int w, int h);
// The wordmark on the Dust picture, sunk into the stone by the same chisel and as worn as the slab: 1 where inked. It is
// cols x rows cells with `pad` more all round, for the grime about it. (ox, oy): where the letters stand in the art's cells.
struct CutCells {
  int w = 0, h = 0, pad = 0;
  std::vector<uint8_t> px;
};
struct PixelWord;
// The cell it is drawn in, `unit` window px to a font pixel: the art's, or finer where that is too coarse for the letters.
int cut_word_dot(int unit, int art_dot);
CutCells cut_word_cells(const PixelWord& word, int cols, int rows, int ox, int oy);
// The slab's cell size in a window that wide: the picture's own, or finer where its words need it.
int tablet_dot(int window_w, int art_dot);

// The slab as a button: it sinks while held, springs back when let go of elsewhere, and opens once it is all the way in.
struct TabletPress {
  float amount = 0.0f;
  bool held = false, chosen = false;
  void down() { held = true; }
  void up(bool over);
  void choose() { chosen = true; }  // Enter or Space
  float target(bool over) const { return chosen || (held && over) ? 1.0f : 0.0f; }
  bool moving(bool over) const { return amount != target(over); }
  void step(bool over, int dt_ms, bool animate);
  bool go() const { return chosen && amount >= 1.0f; }
};

// The curled ends' width in cells for a scroll `h` cells tall.
int scroll_curl_width(int h, bool compact);

}  // namespace javil
