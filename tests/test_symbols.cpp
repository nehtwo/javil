#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>

#include "check.h"
#include "core/pixelart.h"
#include "core/symbols.h"

using namespace javil;

TEST(symbols_first_is_the_maltese_cross) {
  for (int y = 0; y < kSymbol; ++y)
    for (int x = 0; x < kSymbol; ++x) {
      const int ax = std::abs(x - kSymbol / 2), ay = std::abs(y - kSymbol / 2);
      const int along = std::max(ax, ay), across = std::min(ax, ay);
      CHECK_EQ(symbol_at(0, x, y), 2 * across <= along + 1 && 10 * along <= 107 + 5 * across);
    }
}

TEST(symbols_differ_and_fill_their_box) {
  std::set<std::string> big, small;
  for (int s = 0; s < kSymbolCount; ++s) {
    std::string b, t;
    int top = 0, bottom = 0;
    for (int y = 0; y < kSymbol; ++y)
      for (int x = 0; x < kSymbol; ++x) {
        b += symbol_at(s, x, y) ? '#' : '.';
        if (symbol_at(s, x, y)) top += y < 2, bottom += y > kSymbol - 3;
      }
    for (int y = 0; y < kSymbolSmall; ++y)
      for (int x = 0; x < kSymbolSmall; ++x) t += symbol_small_at(s, x, y) ? '#' : '.';
    CHECK(top > 0 && bottom > 0);
    const auto inked = [](const std::string& v) { return int(std::count(v.begin(), v.end(), '#')); };
    CHECK(inked(b) > 150 && inked(t) > 50);
    big.insert(b);
    small.insert(t);
  }
  CHECK_EQ(int(big.size()), kSymbolCount);
  CHECK_EQ(int(small.size()), kSymbolCount);
}

TEST(symbols_outside_and_unknown) {
  CHECK(!symbol_at(0, -1, 5) && !symbol_at(0, kSymbol, 5) && !symbol_at(0, 5, -1) && !symbol_at(0, 5, kSymbol));
  CHECK(!symbol_small_at(3, -1, 5) && !symbol_small_at(3, 5, kSymbolSmall));
  for (int x = 0; x < kSymbol; ++x) CHECK(symbol_at(-1, x, 9) == symbol_at(0, x, 9) && symbol_at(99, x, 9) == symbol_at(0, x, 9));
}

TEST(next_symbol_differs_from_the_last_and_reaches_all) {
  for (int last = -1; last < kSymbolCount; ++last) {
    std::set<int> seen;
    for (uint32_t r = 0; r < 400; ++r) {
      const int next = next_symbol(last, r);
      CHECK(next >= 0 && next < kSymbolCount && next != last);
      seen.insert(next);
    }
    CHECK_EQ(int(seen.size()), last < 0 ? kSymbolCount : kSymbolCount - 1);
  }
}

TEST(symbol_argument) {
  CHECK_EQ(parse_symbol(L"0"), 0);
  CHECK_EQ(parse_symbol(L"17"), 17);
  for (const wchar_t* bad : {L"", L"18", L"-1", L"x", L"3x", L" 3", L"99999999999"}) CHECK_EQ(parse_symbol(bad), -1);
}

TEST(close_cross_leaves_an_outline_when_hovered) {
  for (int s = 0; s < kSymbolCount; ++s) {
    int fill = 0, edge = 0;
    for (int y = -2; y < kCross + 2; ++y)
      for (int x = -2; x < kCross + 2; ++x) {
        fill += cross_at(s, x, y) == Cross::Fill;
        edge += cross_at(s, x, y) == Cross::Edge;
      }
    CHECK(fill > 60 && edge > 60);  // room inside for the hovered look
  }
}

TEST(dim_tile_is_see_through_and_shows_the_symbol) {
  for (int s = 0; s < kSymbolCount; ++s)
    for (float scale : {0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 3.0f}) {
      const DimTile t = dim_tile(s, Rgb{0xFF, 0x80, 0x00}, scale);
      CHECK(t.w > 0 && t.h == 2 * t.w && t.px.size() == size_t(t.w) * size_t(t.h));
      CHECK(t.w >= int(17 * scale) && t.w <= int(29 * scale) + 1);  // about the same size on every screen
      int inked = 0;
      for (uint32_t p : t.px) {
        const uint32_t a = p >> 24, r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        CHECK(a >= 40 && a <= 150);               // what is behind shows through every pixel
        CHECK(r <= a && g <= a && b == 0);        // premultiplied, in the colour asked for
        inked += r > 0;
      }
      CHECK(inked * 8 > int(t.px.size()) && inked * 3 < 2 * int(t.px.size()));
    }
}

TEST(dim_tile_moves_every_second_row_half_along) {
  const DimTile t = dim_tile(1, Rgb{255, 255, 255}, 1.0f);
  const int row = t.w;
  bool same = true;
  for (int y = 0; y < kSymbolSmall; ++y)  // the gap below also holds the next row's edge
    for (int x = 0; x < t.w; ++x)
      same = same && t.px[size_t(y * t.w + (x + row / 2) % t.w)] == t.px[size_t((y + row) * t.w + x)];
  CHECK(same);
}

TEST(dim_ink_is_light_on_every_theme) {
  for (int i = 0; i < kThemeCount; ++i) CHECK(contrast_ratio(dim_ink(ThemeId(i)), Rgb{0, 0, 0}) > 4.0);
  CHECK(dim_ink(ThemeId::Monochrome) == (Rgb{255, 255, 255}));
  CHECK(dim_ink(ThemeId::Acid) == panel_colours(ThemeId::Acid).swatch_light);
}
