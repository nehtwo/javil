#pragma once
// The "Javil" wordmark and the intro's "Onward" and "Memento Mori", as pixel grids from Jacquard 24, and the banner treatment that
// sets them over dithered art: an outline in the base colour and letters that fade into the picture lower down.
#include <cstdint>
#include <vector>

namespace javil {

struct PixelWord {
  const char* const* row = nullptr;  // `rows` strings of equal length, '#' inked
  int rows = 0;
  int width() const;
  bool at(int x, int y) const;  // false outside the grid
};

const PixelWord& javil_wordmark();  // 78 x 31
const PixelWord& onward_word();     // 117 x 25
const PixelWord& memento_word();    // 208 x 25

struct WordStyle {
  int outline_px = 0;       // base-coloured outline width, in output px
  float fill_top = 1.0f;    // share of letter pixels drawn at the word's top row ...
  float fill_bottom = 1.0f; // ... and at its bottom row (the rest let the art through)
  float edge_fill = 1.0f;   // share of outline pixels drawn
  int dot = 1;              // dither cell size, matching the art underneath
  int origin_x = 0, origin_y = 0;  // the word's top-left in the art's pixel grid, so the cells line up
};

struct WordLayers {
  enum : uint8_t { None = 0, Edge = 1, Fill = 2 };
  int w = 0, h = 0;            // including the outline margin
  int text_l = 0, text_t = 0;  // where the letters start inside it (the outline width)
  std::vector<uint8_t> px;     // w*h, row by row
};

// The word at `unit` px per font pixel, with its outline and fades.
WordLayers word_layers(const PixelWord& word, int unit, const WordStyle& st);

// The word as if cut into stone, cols x rows cells, 1 where inked: a solid line round each letter, two cells deep on the
// shaded side (left and top), and slanted hatching over its face. (ox, oy): where it stands in the art's cells.
std::vector<uint8_t> carved_cells(const PixelWord& word, int cols, int rows, int ox, int oy);

}  // namespace javil
