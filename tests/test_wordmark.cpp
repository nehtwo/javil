#include <string>

#include "check.h"
#include "core/wordmark.h"

using namespace javil;

namespace {

bool rows_even(const PixelWord& w) {
  for (int y = 0; y < w.rows; ++y)
    if (int(std::string(w.row[y]).size()) != w.width()) return false;
  return true;
}

int count(const WordLayers& l, uint8_t kind) {
  int n = 0;
  for (uint8_t p : l.px) n += p == kind ? 1 : 0;
  return n;
}

}  // namespace

TEST(wordmark_grids_are_rectangular) {
  CHECK_EQ(javil_wordmark().width(), 78);
  CHECK_EQ(javil_wordmark().rows, 31);
  CHECK(rows_even(javil_wordmark()));
  CHECK_EQ(onward_word().width(), 117);
  CHECK_EQ(onward_word().rows, 25);
  CHECK(rows_even(onward_word()));
  CHECK(!javil_wordmark().at(-1, 0));
  CHECK(!javil_wordmark().at(0, 99));
}

TEST(wordmark_grids_touch_every_edge) {
  // Each grid is cropped to its ink: something is inked in the first and last row and column.
  for (const PixelWord* w : {&javil_wordmark(), &onward_word()}) {
    bool top = false, bottom = false, left = false, right = false;
    for (int x = 0; x < w->width(); ++x) top = top || w->at(x, 0), bottom = bottom || w->at(x, w->rows - 1);
    for (int y = 0; y < w->rows; ++y) left = left || w->at(0, y), right = right || w->at(w->width() - 1, y);
    CHECK(top && bottom && left && right);
  }
}

TEST(word_layers_scale_and_outline) {
  WordStyle st;
  st.outline_px = 3;
  const WordLayers l = word_layers(javil_wordmark(), 2, st);
  CHECK_EQ(l.w, 78 * 2 + 6);
  CHECK_EQ(l.h, 31 * 2 + 6);
  CHECK_EQ(l.text_l, 3);
  int inked = 0;
  for (int y = 0; y < 31; ++y)
    for (int x = 0; x < 78; ++x) inked += javil_wordmark().at(x, y) ? 1 : 0;
  CHECK_EQ(count(l, WordLayers::Fill), inked * 4);  // full fill: every font pixel is unit x unit
  CHECK(count(l, WordLayers::Edge) > 0);
  // The outline only ever sits within 3 px of a letter: the corners of the margin are empty.
  CHECK_EQ(int(l.px[0]), int(WordLayers::None));
}

TEST(word_layers_fade_toward_the_bottom) {
  WordStyle st;
  st.fill_top = 1.0f;
  st.fill_bottom = 0.0f;
  st.dot = 1;
  const WordLayers l = word_layers(javil_wordmark(), 4, st);
  auto row_fill = [&](int y0, int y1) {
    int n = 0, ink = 0;
    for (int y = y0; y < y1; ++y)
      for (int x = 0; x < l.w; ++x) {
        ink += javil_wordmark().at(x / 4, y / 4) ? 1 : 0;
        n += l.px[size_t(y) * size_t(l.w) + size_t(x)] == WordLayers::Fill ? 1 : 0;
      }
    return ink ? double(n) / ink : 0.0;
  };
  CHECK(row_fill(0, 16) > 0.8);           // top rows nearly solid
  CHECK(row_fill(l.h - 16, l.h) < 0.25);  // bottom rows mostly let the art through
}
