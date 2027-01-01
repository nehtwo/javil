#pragma once
// The Settings window's controls: painting only. Rects are physical px and `scale` is the DPI scale; strokes and dots
// are one design px, never under one physical px. Each is drawn in two colours: the ground it lies on and the ink.
#include <string>
#include <string_view>
#include <vector>

#include "core/widgets_logic.h"
#include "ui/gfx.h"

namespace javil::panel {

struct Ink {
  Rgb ground, ink;
};
struct State {
  bool hover = false, focus = false;
  int hover_part = -1;  // the segment, or the stepper's StepPart, under the pointer
};

int design_px(int v, float scale);  // rounded, and at least 1 for any positive v
TextStyle pixel_style(float scale, TextStyle::Align align = TextStyle::Left);

// Ground under a label or a control, 2 px larger than it, so nothing lies on the picture.
void plate(Gfx& g, RectI r, Ink c, float scale);
void label(Gfx& g, std::wstring_view s, RectI r, Ink c, float scale, TextStyle::Align align = TextStyle::Left);
// The dotted keyboard focus outline, `gap` design px outside r. Unlike inversion, which means chosen or hovered.
void focus_outline(Gfx& g, RectI r, Ink c, float scale, int gap = 1);
void heading(Gfx& g, std::wstring_view s, RectI r, Ink c, float scale);  // inverted
// Rects that touch, drawn as one framed row with the chosen one inverted (-1: none).
void segments(Gfx& g, const std::vector<RectI>& r, const std::vector<std::wstring>& labels, int chosen, State st, Ink c,
              float scale);
// A solid arrowhead in the middle of r, pointing left or right.
void arrow(Gfx& g, RectI r, bool left, Rgb c, float scale);
// < NAME >: `r`'s parts from left to right are the arrow, the name and the arrow.
void stepper(Gfx& g, RectI prev, RectI name, RectI next, std::wstring_view text, State st, Ink c, float scale);
void tick(Gfx& g, RectI r, std::wstring_view text, bool on, State st, Ink c, float scale);
void slider(Gfx& g, RectI r, int value, int lo, int hi, State st, Ink c, float scale);
// The value for a pointer at x (physical px), to the nearest `step`.
int slider_value_at(RectI r, int x, int lo, int hi, int step, float scale);
void button(Gfx& g, RectI r, std::wstring_view text, State st, Ink c, float scale);
// `in_use`: another program holds the key; dithered, with its text on a plate.
void key_box(Gfx& g, RectI r, std::wstring_view key, bool listening, bool caret, bool in_use, State st, Ink c, float scale);
// A gothic arch of the theme's two colours (see arch_at), ringed when chosen. `slot`: its Gfx::pixels slot.
void swatch(Gfx& g, int slot, RectI r, Rgb light, Rgb dark, bool chosen, Ink c, float scale);
// The close button, the run's symbol (see cross_at): solid, and just its outline when hovered.
void close_cross(Gfx& g, int slot, int symbol, RectI r, State st, Ink c, float scale);
void meter(Gfx& g, RectI r, float level, Ink c, float scale);    // 0..1
void fill_bar(Gfx& g, RectI r, float share, Ink c, float scale);  // 0..1 solid, the rest dotted
// A framed list from row `top`: the hovered row, else the selected one, inverted; `note` is a last row nobody can pick.
void list(Gfx& g, RectI r, int row_h, const std::vector<std::wstring>& rows, int selected, int hover, int top,
          std::wstring_view note, Ink c, float scale);

}  // namespace javil::panel
