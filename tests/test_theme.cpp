#include "check.h"
#include "core/dither.h"
#include "core/theme.h"

using namespace javil;

TEST(theme_palettes_exact) {
  auto p = palette_for(ThemeId::Paper);
  CHECK(p.base == Rgb{0xF4, 0xF1, 0xE8});
  CHECK(p.dither == Rgb{0x66, 0x66, 0x66});
  CHECK(p.highlight == Rgb{0, 0, 0});
  CHECK(palette_for(ThemeId::BlueScreen).base == Rgb{0, 0, 0xAA});
  CHECK(palette_for(ThemeId::Radiation).dither == Rgb{0xE6, 0xB8, 0x00});
}
TEST(theme_text_contrast) {
  for (auto t : {ThemeId::Monochrome, ThemeId::BlueScreen, ThemeId::Terminal, ThemeId::Radiation, ThemeId::Paper}) {
    auto p = palette_for(t);
    CHECK(contrast_ratio(p.highlight, p.base) >= 4.5);
    CHECK(contrast_ratio(p.dither, p.base) >= 4.5);
  }
}
TEST(theme_keys_roundtrip) {
  CHECK(theme_from_key(L"paper") == ThemeId::Paper);
  CHECK(!theme_from_key(L"pink"));
  for (auto t : {ThemeId::Monochrome, ThemeId::BlueScreen, ThemeId::Terminal, ThemeId::Radiation, ThemeId::Paper})
    CHECK(theme_from_key(theme_key(t)) == t);
  CHECK(theme_label(ThemeId::BlueScreen) == L"BLUE SCREEN");
}
TEST(bayer) {
  CHECK(bayer_threshold(0, 0) == 0.5f / 16);
  CHECK(bayer_threshold(1, 0) == 8.5f / 16);
  int light = 0;
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x) light += dither_is_light(x, y, 0.5f);
  CHECK_EQ(light, 8);
  CHECK(!dither_is_light(0, 0, 0.0f));
  CHECK(dither_is_light(3, 3, 1.0f));
  CHECK_EQ(dot_size_px(1.0f), 3);
  CHECK_EQ(dot_size_px(1.5f), 5);
  CHECK_EQ(dot_size_px(0.2f), 1);
}
