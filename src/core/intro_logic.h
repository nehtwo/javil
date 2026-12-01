#pragma once
// The start-up intro's timing, layout and scroll drawing, free of any window or graphics API so it can be tested.
// The intro shows the whole Annunciation woodcut dithered in the theme's colours: the Javil wordmark in the arch,
// Gabriel's words over the figures, and a scroll that unrolls as a (pretend) loading bar. Clicking the unrolled
// scroll zooms to the wordmark while the rest dissolves to the base colour; then Settings opens.
#include <cstdint>
#include <vector>

#include "core/resolution.h"

namespace javil {

inline constexpr int kIntroLoadMs = 2500;     // the scroll unrolls over this long
inline constexpr int kIntroOnwardMs = 450;    // "Onward" dithers in after that
inline constexpr int kIntroQuoteMs = 7000;    // a new quote this often
inline constexpr int kIntroQuoteFadeMs = 350; // a new quote dithers in
inline constexpr int kIntroZoomMs = 1600;     // zoom to the wordmark while the rest dissolves
inline constexpr int kIntroHoldMs = 650;      // the wordmark alone
inline constexpr int kIntroOutMs = 350;       // the wordmark dissolves, then Settings opens
inline constexpr int kIntroPulsePeriodMs = 1100;

// The art's aspect ratio (the source woodcut is 905 x 1280).
inline constexpr int kArtW = 905, kArtH = 1280;

// Where things sit, as shares of the art's width and height. The quote is centred; the wordmark sits above it
// and the scroll below it, each kIntroGap away.
inline constexpr float kLogoWidth = 0.66f;       // the wordmark's width at most
inline constexpr float kQuoteCenterY = 0.50f;
inline constexpr float kQuoteWidth = 0.80f;
inline constexpr float kQuoteHeight = 0.15f;     // the most the quote plate may take
inline constexpr float kIntroGap = 0.045f;       // space between the three
inline constexpr float kScrollWidth = 0.66f;     // the scroll unrolled, curls included
inline constexpr float kScrollHeight = 0.10f;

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

// Wordmark unit (px per font pixel) for an intro `width` px wide: as large as fits kLogoWidth, at least 1.
int intro_logo_unit(int width, int word_w);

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
// The curled ends' width in cells for a scroll `h` cells tall.
int scroll_curl_width(int h, bool compact);

}  // namespace javil
