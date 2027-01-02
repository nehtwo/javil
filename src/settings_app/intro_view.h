#pragma once
// What the start-up intro shows at a moment in time, painted the same way into its window and into
// --render-intro's PNG.
#include <cstdint>
#include <memory>
#include <vector>

#include "core/backdrop.h"
#include "core/intro_logic.h"
#include "core/intro_plates.h"
#include "core/resolution.h"
#include "core/theme.h"
#include "ui/gfx.h"

namespace javil {

struct IntroView {
  ThemeId theme = ThemeId::Monochrome;
  int64_t ms = 0;        // since the intro opened
  float hover = 0.0f;    // 0..1, eased toward 1 while the pointer is on the button
  float press = 0.0f;    // 0..1, how far the Dust scene's slab has sunk
  int quote = 0;
  int64_t quote_ms = kQuoteSettled;  // since the current quote appeared
  bool zooming = false;
  int64_t zoom_ms = 0;  // since the button was clicked
  bool animate = true;  // Windows animation effects
  float light = 0.0f;   // the Light: the pointer's own light, 0..1, and where it is, in window px
  int light_x = 0, light_y = 0;

  static constexpr int64_t kQuoteSettled = 1'000'000;
};

// Everything that depends only on the window size. Six of the seven scenes are all in `plate`; the rest is Dust's: sizes,
// places and the dithered art's cells.
struct IntroGeometry {
  IntroScene scene = IntroScene::Arch;
  std::shared_ptr<IntroPlate> plate;
  int cell = 1;  // px to a cell of it
  int w = 0, h = 0;  // physical px
  int dot = 1;       // dither cell size
  float scale = 1.0f;
  int art_cols = 0, art_rows = 0;
  std::vector<uint8_t> art_cells;  // 1 where the woodcut is inked
  CutCells carved;                 // the Dust picture's wordmark, cut into its stone, in cells of carved_dot px
  int carved_dot = 1;
  int logo_unit = 1, logo_outline = 1;
  RectI logo;          // the wordmark's letters (its outline reaches logo_outline further out)
  int tablet_dot = 2;  // the slab's own pixel size
  int tablet_cols = 0, tablet_rows = 0;
  int tablet_cx = 0, tablet_cy = 0;  // its centre
};

// The window's size for a work area at a display scale.
Size intro_size(Size work, float scale, IntroScene scene);

// The art is optional: without it (a missing resource) the picture is plain paper.
IntroGeometry intro_geometry(int w, int h, float scale, const ToneMap* art, IntroScene scene);

// Brings the Annunciation to where it is `seconds` into its movement (0: still). The Dust picture never moves.
void move_intro_art(IntroGeometry& g, double seconds);

// The button can be clicked: after the opening, or at once where there is none.
bool intro_loaded(const IntroView& v, const IntroGeometry& g);
// The button, under the pointer, while it can be clicked.
bool hit_intro_button(const IntroView& v, const IntroGeometry& g, int x, int y);
// The quote that a click changes: not the Dust scene's, which has just the one.
bool hit_intro_quote(const IntroView& v, const IntroGeometry& g, int x, int y);
// The whole sequence after the click has run: zoom, hold, dissolve.
bool intro_finished(const IntroView& v, const IntroGeometry& g);

void paint_intro(Gfx& gfx, const IntroView& v, const IntroGeometry& g);

}  // namespace javil
