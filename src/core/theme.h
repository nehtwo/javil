#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

namespace javil {

enum class ThemeId { Monochrome, BlueScreen, Terminal, Radiation, Paper, Acid, Blood };
inline constexpr int kThemeCount = 7;

struct Rgb {
  uint8_t r, g, b;
  friend bool operator==(const Rgb&, const Rgb&) = default;
};

struct Palette {
  Rgb base, dither, highlight;
};

Palette palette_for(ThemeId id);
std::wstring_view theme_key(ThemeId id);
std::wstring_view theme_label(ThemeId id);
std::optional<ThemeId> theme_from_key(std::wstring_view key);

// The Settings window's own colours: text on the window's ground and on its dark (or bright) screen, the picture's
// ink on each, and the two colours of the theme's swatch.
struct PanelColours {
  Rgb ground, ink, screen, screen_ink, art, screen_art, swatch_light, swatch_dark;
};
PanelColours panel_colours(ThemeId id);

// The order the Settings window shows the themes in, the default first.
ThemeId theme_in_order(int i);
int theme_order(ThemeId id);

// The colour of the symbols that dim the screen while an area is picked: the theme's own, and light on every theme.
Rgb dim_ink(ThemeId id);

// WCAG 2.x contrast ratio, in [1, 21].
double contrast_ratio(Rgb a, Rgb b);

}  // namespace javil
