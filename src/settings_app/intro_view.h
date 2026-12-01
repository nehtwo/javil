#pragma once
// What the start-up intro shows at a moment in time, painted the same way into its window and into
// --render-intro's PNG.
#include <cstdint>
#include <vector>

#include "core/backdrop.h"
#include "core/resolution.h"
#include "core/theme.h"
#include "ui/gfx.h"

namespace javil {

struct IntroView {
  ThemeId theme = ThemeId::Monochrome;
  int64_t ms = 0;        // since the intro opened
  float hover = 0.0f;    // 0..1, eased toward 1 while the pointer is on the unrolled scroll
  int64_t pulse_ms = 0;  // drives the hover pulse
  int quote = 0;
  int64_t quote_ms = kQuoteSettled;  // since the current quote appeared
  bool zooming = false;
  int64_t zoom_ms = 0;  // since the scroll was clicked
  bool animate = true;  // Windows animation effects

  static constexpr int64_t kQuoteSettled = 1'000'000;
};

// Everything that depends only on the window size: sizes, places and the dithered art's cells.
struct IntroGeometry {
  int w = 0, h = 0;  // physical px
  int dot = 1;       // dither cell size
  float scale = 1.0f;
  int art_cols = 0, art_rows = 0;
  std::vector<uint8_t> art_cells;  // 1 where the woodcut is inked
  int logo_unit = 1, logo_outline = 1;
  RectI logo;          // the wordmark's letters (its outline reaches logo_outline further out)
  RectI quote_area;    // the plate the quotes sit on
  int scroll_dot = 2;  // the scroll's own, chunkier pixel size
  int scroll_full_cells = 0, scroll_h_cells = 0;
  int scroll_cx = 0, scroll_cy = 0;  // the unrolled scroll's centre
};

// The art is optional: without it (a missing resource) the picture is plain base colour.
IntroGeometry intro_geometry(int w, int h, float scale, const ToneMap* art);

bool intro_loaded(const IntroView& v);
// The unrolled scroll, under the pointer, while it can be clicked.
bool hit_intro_scroll(const IntroView& v, const IntroGeometry& g, int x, int y);
bool hit_intro_quote(const IntroView& v, const IntroGeometry& g, int x, int y);
// The whole sequence after the click has run: zoom, hold, dissolve.
bool intro_finished(const IntroView& v);

void paint_intro(Gfx& gfx, const IntroView& v, const IntroGeometry& g);

}  // namespace javil
