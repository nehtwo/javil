#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

namespace javil {

enum class ThemeId { Monochrome, BlueScreen, Terminal, Radiation, Paper };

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

// WCAG 2.x contrast ratio, in [1, 21].
double contrast_ratio(Rgb a, Rgb b);

}  // namespace javil
