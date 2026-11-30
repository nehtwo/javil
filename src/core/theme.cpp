#include "core/theme.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace javil {

namespace {

struct ThemeInfo {
  ThemeId id;
  std::wstring_view key;
  std::wstring_view label;
  Palette palette;
};

constexpr std::array<ThemeInfo, 5> kThemes{{
    {ThemeId::Monochrome, L"mono", L"MONOCHROME", {{0x00, 0x00, 0x00}, {0xAA, 0xAA, 0xAA}, {0xFF, 0xFF, 0xFF}}},
    {ThemeId::BlueScreen, L"bluescreen", L"BLUE SCREEN", {{0x00, 0x00, 0xAA}, {0xAA, 0xAA, 0xAA}, {0xFF, 0xFF, 0xFF}}},
    {ThemeId::Terminal, L"terminal", L"TERMINAL", {{0x00, 0x11, 0x00}, {0x22, 0xCC, 0x44}, {0xCC, 0xFF, 0xCC}}},
    {ThemeId::Radiation, L"radiation", L"RADIATION", {{0x17, 0x12, 0x00}, {0xE6, 0xB8, 0x00}, {0xFF, 0xF0, 0xA6}}},
    {ThemeId::Paper, L"paper", L"PAPER", {{0xF4, 0xF1, 0xE8}, {0x66, 0x66, 0x66}, {0x00, 0x00, 0x00}}},
}};

const ThemeInfo& info(ThemeId id) {
  for (const auto& t : kThemes)
    if (t.id == id) return t;
  return kThemes[0];
}

double linear(uint8_t c) {
  double v = c / 255.0;
  return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double luminance(Rgb c) { return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b); }

}  // namespace

Palette palette_for(ThemeId id) { return info(id).palette; }
std::wstring_view theme_key(ThemeId id) { return info(id).key; }
std::wstring_view theme_label(ThemeId id) { return info(id).label; }

std::optional<ThemeId> theme_from_key(std::wstring_view key) {
  for (const auto& t : kThemes)
    if (t.key == key) return t.id;
  return std::nullopt;
}

double contrast_ratio(Rgb a, Rgb b) {
  double la = luminance(a), lb = luminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

}  // namespace javil
