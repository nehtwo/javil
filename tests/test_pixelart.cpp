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
  for (int size : {16, 20, 24, 32, 48, 256})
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
}
