#include "core/pixelart.h"

#include <cstring>

namespace javil {

namespace {

using Glyph = std::array<const char*, 7>;

// Same style as the QRush 5x7 font: 1 px strokes, x-height letters on rows 2-6, i and j dotted on row 0.
const Glyph kJ = {"...#.", ".....", "...#.", "...#.", "...#.", "#..#.", ".##.."};
const Glyph kA = {".....", ".....", ".###.", "....#", ".####", "#...#", ".####"};
const Glyph kV = {".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."};
const Glyph kI = {"..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."};
const Glyph kL = {".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."};

}  // namespace

const std::array<const char*, 7>* glyph5x7(char c) {
  switch (c) {
    case 'j': return &kJ;
    case 'a': return &kA;
    case 'v': return &kV;
    case 'i': return &kI;
    case 'l': return &kL;
    default: return nullptr;
  }
}

int pixel_text_width(std::string_view text, int scale) {
  if (text.empty()) return 0;
  return (6 * int(text.size()) - 1) * scale;
}

// Logo art: "Ja" stacked over "vil" (64 and 32) and "J" (16), from the Javil wordmark's Jacquard 24 pixels
// (core/wordmark.cpp). 64 is the font at one pixel per font pixel; 32 and 16 are it scaled down. Letters are
// H with a 1 px B outline. The Rec variants swap B and H, move the letters to the left edge and add a record
// dot in the bottom-right corner.
const char* const kLogo64[64] = {
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "............BBBBBBBBBBB..BBB..BBB...............................",
    "...........BBHHHHHHHHHBBBBHB.BBHB...............................",
    "..........BBHHHHHHHHHHHBBHHBBBHHB...............................",
    "..........BHHBBBBBBHHHHHHHBBBHHBB...............................",
    "..........BHBB....BBHHHHHBBBHHBB................................",
    "..........BBB......BBBBBBBBHHHB.................................",
    ".....................BBBBBHHHHB.................................",
    ".....................BHHBBHHHHB.................................",
    ".....................BHHBBHHHHB........BBBBBBBB.................",
    ".....................BHHBBHHHHB.......BBHHHHHHBB................",
    ".................BBBBBHHBBHHHHB......BBHHHHHHHHBBBB.............",
    ".................BHHHHHHBBHHHHB.....BBHHBBBBHHHHHHB.............",
    ".................BHHHHHHBBHHHHB....BBHHHB..BHHHHHHB.............",
    ".................BBBBBHHBBHHHHB....BHHHHB..BHHHHBBB.............",
    ".................BBBBBHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".................BHHHHHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".................BHHHHHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".................BBBBBHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".....................BHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".....................BHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".....................BHHBBHHHHB....BHHHHB..BHHHHB...............",
    ".....................BHHBBHHHHB..BBBHHHHBBBBHHHHBBB.............",
    ".....................BHHBBHHHHB..BHHHHHHHHHHHHHHHHB.............",
    ".....................BHHBBHHHHB..BHHHHHHHHHHHHHHHHB.............",
    ".....................BHHBBHHHHB..BBBBHHHHHHBBHHHHBB.............",
    ".....................BHHBBHHHHB.....BBHHHHBBBHHHBBB.............",
    ".....................BHHBBHHHHB....BBBBBBBB.BBBBBHB.............",
    ".............BBBBBBBBBHHBBHHHBB....BHHHHB.....BBHHB.............",
    "............BBHHHHHHHHHBBBHHBB.....BHHHHB....BBHHHB.............",
    "...........BBHHHHHHHHHBBBHHBB......BHHHHB....BHHHHB.............",
    "...........BHHBBBHHHHHHHHHBB.......BHHHHB....BHHHHB.............",
    "...........BHBB.BBHHHHHHHBB........BBBBBB....BHHHHB.............",
    "...........BBB...BBBBBBBBB...................BHHHHB.............",
    "................BBBB....BBBB........BBBB.....BHHHHB.............",
    "...............BBHHBB..BBHHBB......BBHHBB....BHHHHB.............",
    "..............BBHHHHBBBBHHHHBB...BBBHHHHBBB..BHHHHB.............",
    "..............BHHHHHHBBHHHHHHBBBBBHHHHHHHHB..BHHHHB.............",
    "..............BBHHHHHHBBHHHHHHHHBBHHHHHHHHB..BHHHHB.............",
    "...............BBHHHHHBBBHHHHHHHBBBBHHHHBBB..BHHHHB.............",
    "................BBHHHHB.BBHHHHBBB..BHHHHB....BHHHHB.............",
    ".................BHHHHB..BHHHHB....BHHHHB....BHHHHB.............",
    ".................BHHHHB..BHHHHB....BHHHHB....BHHHHB.............",
    ".................BHHHHB..BHHHHB....BHHHHB....BHHHHB.............",
    ".................BHHHHB..BHHHHB....BHHHHB....BHHHHB.............",
    ".................BHHHHB..BHHHHB....BHHHHB....BHHHHB.............",
    ".................BHHHHB..BHHHHB....BHHHHB....BHHHHB.............",
    "...............BBBHHHHBBBBHHHBB..BBBHHHHBBBBBBHHHHBBB...........",
    "...............BHHHHHHHHHHHHBB...BHHHHHHHHBBHHHHHHHHB...........",
    "...............BHHHHHHHHHHHBB....BHHHHHHHBBBHHHHHHHBB...........",
    "...............BBBBHHHHHHHBB.....BBBHHHHBB.BBBHHHHBB............",
    "..................BBHHHHHBB........BHHHBB....BHHHBB.............",
    "...................BBBBBBB.........BBBBB.....BBBBB..............",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
};

const char* const kLogo64Rec[64] = {
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "................................................................",
    "..HHHHHHHHHHH..HHH..HHH.........................................",
    ".HHBBBBBBBBBHHHHBH.HHBH.........................................",
    "HHBBBBBBBBBBBHHBBHHHBBH.........................................",
    "HBBHHHHHHBBBBBBBHHHBBHH.........................................",
    "HBHH....HHBBBBBHHHBBHH..........................................",
    "HHH......HHHHHHHHBBBH...........................................",
    "...........HHHHHBBBBH...........................................",
    "...........HBBHHBBBBH...........................................",
    "...........HBBHHBBBBH........HHHHHHHH...........................",
    "...........HBBHHBBBBH.......HHBBBBBBHH..........................",
    ".......HHHHHBBHHBBBBH......HHBBBBBBBBHHHH.......................",
    ".......HBBBBBBHHBBBBH.....HHBBHHHHBBBBBBH.......................",
    ".......HBBBBBBHHBBBBH....HHBBBH..HBBBBBBH.......................",
    ".......HHHHHBBHHBBBBH....HBBBBH..HBBBBHHH.......................",
    ".......HHHHHBBHHBBBBH....HBBBBH..HBBBBH.........................",
    ".......HBBBBBBHHBBBBH....HBBBBH..HBBBBH.........................",
    ".......HBBBBBBHHBBBBH....HBBBBH..HBBBBH.........................",
    ".......HHHHHBBHHBBBBH....HBBBBH..HBBBBH.........................",
    "...........HBBHHBBBBH....HBBBBH..HBBBBH.........................",
    "...........HBBHHBBBBH....HBBBBH..HBBBBH.........................",
    "...........HBBHHBBBBH....HBBBBH..HBBBBH.........................",
    "...........HBBHHBBBBH..HHHBBBBHHHHBBBBHHH.......................",
    "...........HBBHHBBBBH..HBBBBBBBBBBBBBBBBH.......................",
    "...........HBBHHBBBBH..HBBBBBBBBBBBBBBBBH.......................",
    "...........HBBHHBBBBH..HHHHBBBBBBHHBBBBHH.......................",
    "...........HBBHHBBBBH.....HHBBBBHHHBBBHHH.......................",
    "...........HBBHHBBBBH....HHHHHHHH.HHHHHBH.......................",
    "...HHHHHHHHHBBHHBBBHH....HBBBBH.....HHBBH.......................",
    "..HHBBBBBBBBBHHHBBHH.....HBBBBH....HHBBBH.......................",
    ".HHBBBBBBBBBHHHBBHH......HBBBBH....HBBBBH.......................",
    ".HBBHHHBBBBBBBBBHH.......HBBBBH....HBBBBH.......................",
    ".HBHH.HHBBBBBBBHH........HHHHHH....HBBBBH.......................",
    ".HHH...HHHHHHHHH...................HBBBBH.......................",
    "......HHHH....HHHH........HHHH.....HBBBBH.......................",
    ".....HHBBHH..HHBBHH......HHBBHH....HBBBBH.......................",
    "....HHBBBBHHHHBBBBHH...HHHBBBBHHH..HBBBBH.......................",
    "....HBBBBBBHHBBBBBBHHHHHBBBBBBBBH..HBBBBH.......................",
    "....HHBBBBBBHHBBBBBBBBHHBBBBBBBBH..HBBBBH.......................",
    ".....HHBBBBBHHHBBBBBBBHHHHBBBBHHH..HBBBBH.......................",
    "......HHBBBBH.HHBBBBHHH..HBBBBH....HBBBBH.......................",
    ".......HBBBBH..HBBBBH....HBBBBH....HBBBBH.......................",
    ".......HBBBBH..HBBBBH....HBBBBH....HBBBBH.......................",
    ".......HBBBBH..HBBBBH....HBBBBH....HBBBBH.......................",
    ".......HBBBBH..HBBBBH....HBBBBH....HBBBBH.......................",
    ".......HBBBBH..HBBBBH....HBBBBH....HBBBBH.............BBBBBB....",
    ".......HBBBBH..HBBBBH....HBBBBH....HBBBBH...........BBHHHHHHBB..",
    ".....HHHBBBBHHHHBBBHH..HHHBBBBHHHHHHBBBBHHH........BHHHHHHHHHHB.",
    ".....HBBBBBBBBBBBBHH...HBBBBBBBBHHBBBBBBBBH........BHHHHHHHHHHB.",
    ".....HBBBBBBBBBBBHH....HBBBBBBBHHHBBBBBBBHH.......BHHHHHHHHHHHHB",
    ".....HHHHBBBBBBBHH.....HHHBBBBHH.HHHBBBBHH........BHHHHHHHHHHHHB",
    "........HHBBBBBHH........HBBBHH....HBBBHH.........BHHHHHHHHHHHHB",
    ".........HHHHHHH.........HHHHH.....HHHHH..........BHHHHHHHHHHHHB",
    "..................................................BHHHHHHHHHHHHB",
    "..................................................BHHHHHHHHHHHHB",
    "...................................................BHHHHHHHHHHB.",
    "...................................................BHHHHHHHHHHB.",
    "....................................................BBHHHHHHBB..",
    "......................................................BBBBBB....",
};

const char* const kLogo32[32] = {
    "....BBBBBBBBBBBBB...............",
    "...BBHHHHHHBHBBHB...............",
    "...BHBBBBHHHHBBHB...............",
    "...BBB..BBBBBBHBB...............",
    ".........BBBBHHB................",
    ".........BHHBHHB....BBBBBB......",
    ".......BBBHHBHHB...BBHHHHBBB....",
    ".......BHHHHBHHB..BBHBBBHHHB....",
    ".......BBBHHBHHB..BHHB.BHHBB....",
    ".......BHHHHBHHB..BHHB.BHHB.....",
    ".......BHHHHBHHB..BHHB.BHHB.....",
    ".......BBBHHBHHB..BHHB.BHHB.....",
    ".........BHHBHHB.BBHHBBBHHB.....",
    ".........BHHBHHB.BHHHBBHHHBB....",
    ".........BHHBHHB.BHHHHHHHHHB....",
    ".........BHHBHHB.BBBHHHBHHBB....",
    "....BBBBBBHHBHHB..BBBBBBBBHB....",
    "....BHHHHHHBBHBB..BHHB..BHHB....",
    "....BHBHHHHHHBB...BHHB..BHHB....",
    "....BBBBHHHHBB....BBBB..BHHB....",
    "......BBBBBBBBB...BBBB..BHHB....",
    ".....BBHHBBBHHBB.BBHHBB.BHHB....",
    ".....BHHHHBHHHHBBBHHHHB.BHHB....",
    ".....BBHHHBBHHHHBBBHHBB.BHHB....",
    "......BBHHBBBHHBB.BHHB..BHHB....",
    ".......BHHB.BHHB..BHHB..BHHB....",
    ".......BHHB.BHHB..BHHB..BHHB....",
    ".......BHHBBBHHB.BBHHB.BBHHB....",
    "......BBHHHBHHBB.BHHHBBBHHHBB...",
    "......BHHHHHHBB..BHHHHBBHHHHB...",
    "......BBBHHHBB...BBHHBBBBHHBB...",
    "........BBBBB.....BBBB..BBBB....",
};

const char* const kLogo32Rec[32] = {
    ".HHHHHHHHHHHHH..................",
    "HHBBBBBBHBHHBH..................",
    "HBHHHHBBBBHHBH..................",
    "HHH..HHHHHHBHH..................",
    "......HHHHBBH...................",
    "......HBBHBBH....HHHHHH.........",
    "....HHHBBHBBH...HHBBBBHHH.......",
    "....HBBBBHBBH..HHBHHHBBBH.......",
    "....HHHBBHBBH..HBBH.HBBHH.......",
    "....HBBBBHBBH..HBBH.HBBH........",
    "....HBBBBHBBH..HBBH.HBBH........",
    "....HHHBBHBBH..HBBH.HBBH........",
    "......HBBHBBH.HHBBHHHBBH........",
    "......HBBHBBH.HBBBHHBBBHH.......",
    "......HBBHBBH.HBBBBBBBBBH.......",
    "......HBBHBBH.HHHBBBHBBHH.......",
    ".HHHHHHBBHBBH..HHHHHHHHBH.......",
    ".HBBBBBBHHBHH..HBBH..HBBH.......",
    ".HBHBBBBBBHH...HBBH..HBBH.......",
    ".HHHHBBBBHH....HHHH..HBBH.......",
    "...HHHHHHHHH...HHHH..HBBH.......",
    "..HHBBHHHBBHH.HHBBHH.HBBH.......",
    "..HBBBBHBBBBHHHBBBBH.HBBH.......",
    "..HHBBBHHBBBBHHHBBHH.HBBH.......",
    "...HHBBHHHBBHH.HBBH..HBBH.......",
    "....HBBH.HBBH..HBBH..HBBH.......",
    "....HBBH.HBBH..HBBH..HBBH..BBBB.",
    "....HBBHHHBBH.HHBBH.HHBBH.BHHHHB",
    "...HHBBBHBBHH.HBBBHHHBBBHHBHHHHB",
    "...HBBBBBBHH..HBBBBHHBBBBHBHHHHB",
    "...HHHBBBHH...HHBBHHHHBBHHBHHHHB",
    ".....HHHHH.....HHHH..HHHH..BBBB.",
};

const char* const kLogo16[16] = {
    "...BBBBBBB.BBB..",
    "..BBHHHHHBBBHB..",
    "..BHBBBHHHBHBB..",
    "..BBB.BBBBHHB...",
    "......BBHBHHB...",
    "......BHHBHHB...",
    "......BBHBHHB...",
    "......BHHBHHB...",
    "......BBHBHHB...",
    ".......BHBHHB...",
    ".......BHBHHB...",
    ".......BHBHHB...",
    "...BBBBBHBHHB...",
    "...BHHHHHBHBB...",
    "...BBBHHHHBB....",
    ".....BBBBBB.....",
};

const char* const kLogo16Rec[16] = {
    ".HHHHHHH.HHH....",
    "HHBBBBBHHHBH....",
    "HBHHHBBBHBHH....",
    "HHH.HHHHBBH.....",
    "....HHBHBBH.....",
    "....HBBHBBH.....",
    "....HHBHBBH.....",
    "....HBBHBBH.....",
    "....HHBHBBH.....",
    ".....HBHBBH.....",
    ".....HBHBBH.....",
    ".....HBHBBH.BBB.",
    ".HHHHHBHBBHBHHHB",
    ".HBBBBBHBHHBHHHB",
    ".HHHBBBBHH.BHHHB",
    "...HHHHHH...BBB.",
};


namespace {

void blit(std::vector<uint32_t>& out, int size, const char* const* art, int n, int scale, const Palette& p) {
  const int span = n * scale;
  const int off = (size - span) / 2;
  const uint32_t col[3] = {bgra(p.base), bgra(p.dither), bgra(p.highlight)};
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      uint32_t v;
      switch (art[y][x]) {
        case 'B': v = col[0]; break;
        case 'D': v = col[1]; break;
        case 'H': v = col[2]; break;
        case 'X': v = ((x + y) & 1) ? col[1] : col[0]; break;
        default: continue;
      }
      for (int dy = 0; dy < scale; ++dy)
        for (int dx = 0; dx < scale; ++dx) out[size_t(off + y * scale + dy) * size + size_t(off + x * scale + dx)] = v;
    }
}

}  // namespace

std::vector<uint32_t> render_icon_pixels(int size, ThemeId theme, bool recording) {
  std::vector<uint32_t> out(size_t(size) * size, 0u);
  auto p = palette_for(theme);
  if (size >= 64)
    blit(out, size, recording ? kLogo64Rec : kLogo64, 64, size / 64, p);
  else if (size >= 32)
    blit(out, size, recording ? kLogo32Rec : kLogo32, 32, size / 32, p);
  else if (size >= 16)
    blit(out, size, recording ? kLogo16Rec : kLogo16, 16, size / 16, p);
  return out;
}

}  // namespace javil
