#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "core/theme.h"

namespace javil {

// 5x7 pixel font. Rows are 5 chars, '#' on, '.' off. Only the glyphs j a v i l exist; others give nullptr.
const std::array<const char*, 7>* glyph5x7(char c);

// Width in pixels of `text` set in the 5x7 font with 1 px between letters.
int pixel_text_width(std::string_view text, int scale);

// Logo art in the wordmark's Jacquard 24: "Ja" over "vil" at 64 and 32, "J" at 16. '.' transparent, 'B' base,
// 'D' dither, 'H' highlight, 'X' checker ((x+y)&1 ? D : B).
extern const char* const kLogo64[64];
extern const char* const kLogo64Rec[64];
extern const char* const kLogo32[32];
extern const char* const kLogo16[16];
extern const char* const kLogo32Rec[32];
extern const char* const kLogo16Rec[16];

// Opaque BGRA (premultiplication is the identity); transparent is 0.
constexpr uint32_t bgra(Rgb c) { return 0xFF000000u | (uint32_t(c.r) << 16) | (uint32_t(c.g) << 8) | c.b; }

// Premultiplied BGRA, size*size. Uses the 64 art at floor(size/64) when size >= 64, the 32 art at floor(size/32)
// when size >= 32, else the 16 art at floor(size/16), centred with transparent padding. Sizes below 16 render empty.
std::vector<uint32_t> render_icon_pixels(int size, ThemeId theme, bool recording);

}  // namespace javil
