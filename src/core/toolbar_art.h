#pragma once
// The editors' toolbar as a picture in the style of the Annunciation: icons cut in fine slanting lines, Gabriel's face at
// the left end and Mary's at the right, and the Settings picture's frame round it all. Pure pixels, no graphics API.
#include <cstdint>
#include <vector>

#include "core/shot_toolbar.h"
#include "core/theme.h"

namespace javil {

// The theme's Settings window colours, and the two its faces are printed in.
struct BarInks {
  Rgb ground, ink, face_light, face_dark;
};
BarInks bar_inks(ThemeId theme);
// `part` of the way (0..1) from a to b.
Rgb blend(Rgb a, Rgb b, float part);

struct BarPicture {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // opaque BGRA
};

// A framed plate; `engraved`: with short fading lines along its top and bottom. `zoom`: toolbar_zoom.
BarPicture bar_plate(int w, int h, float zoom, ThemeId theme, bool engraved);

struct ToolbarLook {
  bool live = false;
  int chosen = -1, hover = -1;  // Btn
  bool can_undo = true, can_clear = true;
  bool operator==(const ToolbarLook&) const = default;
};
// The whole toolbar, toolbar_size big. The button under the pointer is inverted; the chosen tool's too, with a line
// inside its edge. Undo and Clear with nothing to do are faint.
BarPicture toolbar_picture(const ToolbarLook& look, float zoom, ThemeId theme);

// Play or pause on a plate, in `slot`.
void draw_play(BarPicture& pic, RectI slot, bool playing, bool hover, float zoom, ThemeId theme);

}  // namespace javil
