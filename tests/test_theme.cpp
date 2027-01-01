#include "check.h"
#include "core/dither.h"
#include "core/settings.h"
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
  for (auto t : {ThemeId::Monochrome, ThemeId::BlueScreen, ThemeId::Terminal, ThemeId::Radiation, ThemeId::Paper,
                 ThemeId::Acid, ThemeId::Blood}) {
    auto p = palette_for(t);
    CHECK(contrast_ratio(p.highlight, p.base) >= 4.5);
    CHECK(contrast_ratio(p.dither, p.base) >= 4.5);
  }
}
TEST(theme_keys_roundtrip) {
  CHECK(theme_from_key(L"paper") == ThemeId::Paper);
  CHECK(!theme_from_key(L"pink"));
  for (auto t : {ThemeId::Monochrome, ThemeId::BlueScreen, ThemeId::Terminal, ThemeId::Radiation, ThemeId::Paper,
                 ThemeId::Acid, ThemeId::Blood})
    CHECK(theme_from_key(theme_key(t)) == t);
  CHECK(theme_label(ThemeId::BlueScreen) == L"BLUE SCREEN");
}
TEST(theme_acid) {
  CHECK(theme_from_key(L"acid") == ThemeId::Acid);
  CHECK(theme_label(ThemeId::Acid) == L"ACID");
  const Palette p = palette_for(ThemeId::Acid);
  CHECK(p.base == Rgb{0xE3, 0xE5, 0xDE});
  CHECK(p.dither == Rgb{0x5A, 0x63, 0x10});
  CHECK(p.highlight == Rgb{0x16, 0x16, 0x16});
  CHECK(default_settings().theme == ThemeId::Monochrome);
}
TEST(theme_blood_is_black_and_red_with_white_text) {
  CHECK(theme_from_key(L"blood") == ThemeId::Blood);
  CHECK(theme_label(ThemeId::Blood) == L"BLOOD");
  const Rgb black{0, 0, 0}, white{0xFF, 0xFF, 0xFF}, red{0xB8, 0x14, 0x1F};
  const PanelColours c = panel_colours(ThemeId::Blood);
  CHECK(c.ground == black && c.ink == white && c.screen == red && c.screen_ink == white);
  CHECK(c.art == (Rgb{0x5C, 0x0A, 0x10}));         // the picture is red on the black ground
  CHECK(c.screen_art == (Rgb{0x46, 0x08, 0x0C}));  // and black on the red one, though the text is white
  CHECK(c.swatch_light == red && c.swatch_dark == black);
  const Palette p = palette_for(ThemeId::Blood);
  CHECK(p.base == black && p.highlight == white);
  CHECK(p.dither == (Rgb{0xE4, 0x20, 0x2B}));  // brighter: it has to be read on black
}
TEST(theme_panel_colours) {
  for (int i = 0; i < kThemeCount; ++i) {
    CHECK_EQ(theme_order(theme_in_order(i)), i);
    const PanelColours c = panel_colours(theme_in_order(i));
    CHECK(contrast_ratio(c.ink, c.ground) >= 4.5);
    CHECK(contrast_ratio(c.screen_ink, c.screen) >= 4.5);
  }
  CHECK(theme_in_order(0) == ThemeId::Monochrome);  // the default comes first
  CHECK(theme_in_order(4) == ThemeId::Paper);
  CHECK(theme_in_order(5) == ThemeId::Acid);
  CHECK(theme_in_order(6) == ThemeId::Blood);
  CHECK(panel_colours(ThemeId::Acid).screen == Rgb{0xC3, 0xD4, 0x28});
  CHECK(panel_colours(ThemeId::BlueScreen).ground == Rgb{0xC6, 0xCA, 0xD6});
  CHECK(panel_colours(ThemeId::Radiation).swatch_light == Rgb{0xE6, 0xB8, 0x00});
  CHECK(panel_colours(ThemeId::Monochrome).art == Rgb{0x80, 0x80, 0x80});         // halfway, rounded
  CHECK(panel_colours(ThemeId::Monochrome).screen_art == Rgb{0x9E, 0x9E, 0x9E});  // 62 %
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
