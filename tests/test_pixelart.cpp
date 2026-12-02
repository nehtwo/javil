#include <cstring>
#include <string>

#include "check.h"
#include "core/pixelart.h"

using namespace javil;

TEST(glyphs_shape) {
  for (char c : std::string("javil")) {
    auto g = glyph5x7(c);
    CHECK(g);
    if (!g) continue;
    for (auto r : *g) CHECK_EQ(strlen(r), 5u);
  }
  CHECK(glyph5x7('z') == nullptr);
  CHECK_EQ(pixel_text_width("javil", 1), 29);
  CHECK_EQ(pixel_text_width("javil", 3), 87);
}
TEST(logo_art_shape) {
  for (int y = 0; y < 64; ++y) {
    CHECK_EQ(strlen(kLogo64[y]), 64u);
    CHECK_EQ(strlen(kLogo64Rec[y]), 64u);
    CHECK(strspn(kLogo64[y], ".BDHX") == 64);
    CHECK(strspn(kLogo64Rec[y], ".BDHX") == 64);
  }
  for (int y = 0; y < 32; ++y) {
    CHECK_EQ(strlen(kLogo32[y]), 32u);
    CHECK_EQ(strlen(kLogo32Rec[y]), 32u);
    CHECK(strspn(kLogo32[y], ".BDHX") == 32);
    CHECK(strspn(kLogo32Rec[y], ".BDHX") == 32);
  }
  for (int y = 0; y < 16; ++y) {
    CHECK_EQ(strlen(kLogo16[y]), 16u);
    CHECK_EQ(strlen(kLogo16Rec[y]), 16u);
    CHECK(strspn(kLogo16[y], ".BDHX") == 16);
    CHECK(strspn(kLogo16Rec[y], ".BDHX") == 16);
  }
}
TEST(icon_pixels_palette_only) {
  for (int size : {16, 20, 24, 32, 48, 64, 128, 256})
    for (bool rec : {false, true}) {
      auto px = render_icon_pixels(size, ThemeId::Terminal, rec);
      auto p = palette_for(ThemeId::Terminal);
      CHECK_EQ(px.size(), size_t(size * size));
      bool any = false;
      for (uint32_t v : px) {
        CHECK(v == 0 || v == bgra(p.base) || v == bgra(p.dither) || v == bgra(p.highlight));
        any |= v != 0;
      }
      CHECK(any);
    }
  auto px = render_icon_pixels(24, ThemeId::Monochrome, false);
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 24; ++x)
      if (x < 4 || x >= 20 || y < 4 || y >= 20) CHECK_EQ(px[y * 24 + x], 0u);
}
TEST(icon_recording_differs) {
  CHECK(render_icon_pixels(32, ThemeId::Terminal, false) != render_icon_pixels(32, ThemeId::Terminal, true));
  CHECK(render_icon_pixels(16, ThemeId::Terminal, false) != render_icon_pixels(16, ThemeId::Terminal, true));
  CHECK(render_icon_pixels(64, ThemeId::Terminal, false) != render_icon_pixels(64, ThemeId::Terminal, true));
}

TEST(icon_256_is_the_64_art_at_four_times) {
  const auto big = render_icon_pixels(256, ThemeId::Monochrome, false);
  const auto p = palette_for(ThemeId::Monochrome);
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x) {
      const char c = kLogo64[y][x];
      const uint32_t want = c == 'B' ? bgra(p.base) : c == 'H' ? bgra(p.highlight) : c == 'D' ? bgra(p.dither) : 0u;
      if (c == 'X') continue;
      for (int d = 0; d < 4; ++d) CHECK_EQ(big[size_t(y * 4 + d) * 256 + size_t(x * 4 + d)], want);
    }
}
