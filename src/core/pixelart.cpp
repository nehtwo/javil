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

// Logo art, generated once from chunky 2 px stroke letters ("ja" checker faces over "vil" solid faces with a
// D bevel on the lower/right edge, B outline). The Rec variants swap B and H and add a record dot.
const char* const kLogo32[32] = {
    "........BBBB....................",
    "........BXXB....................",
    "........BXXB....................",
    "........BBBB....................",
    "........BBBB.BBBBBBBB...........",
    "........BXXBBBXXXXXXBB..........",
    "........BXXBBXXBBBBXXB..........",
    "........BXXBBBBBBBBXXB..........",
    "........BXXBBBXXXXXXXB..........",
    "........BXXBBXXBBBBXXB..........",
    "........BXXBBXXB..BXXB..........",
    "....BBBBBXXBBXXB.BBXXB..........",
    "....BXXBBXXBBXXBBBXXXB..........",
    "....BXXXXXXBBBXXXXXXXB..........",
    "....BBXXXXBB.BXXXXXXBB..........",
    ".....BBBBBB..BBBBBBBB...........",
    ".............BBBB.BBBBBB........",
    ".............BHDB.BHHHDB........",
    ".............BDDB.BDDHDB........",
    ".............BBBB.BBBHDB........",
    "BBBB....BBBBBBBBB...BHDB........",
    "BHDB....BHDBDDHDB...BHDB........",
    "BHDBB..BBHDBBBHDB...BHDB........",
    "BDHDB..BHHDB.BHDB...BHDB........",
    "BBHDBBBBHDBB.BHDB...BHDB........",
    ".BDHDBBHHDB..BHDB...BHDB........",
    ".BBHDBBHDBB..BHDB...BHDB........",
    "..BDHHHHDB...BHDB...BHDB........",
    "..BBHHHDBB.BBBHDBBBBBHDBBB......",
    "...BDHHDB..BHHHHHDBHHHHHDB......",
    "...BBDDBB..BDDDDDDBDDDDDDB......",
    "....BBBB...BBBBBBBBBBBBBBB......",
};

const char* const kLogo16[16] = {
    "................",
    ".....BBBB.......",
    ".....BHHB.......",
    ".....BHHB.......",
    ".....BBBB.......",
    ".....BHHB.......",
    ".....BHHB.......",
    ".....BHHB.......",
    ".....BHHB.......",
    ".....BHHB.......",
    "...BBBHHB.......",
    "...BHBHHB.......",
    "...BHHHHB.......",
    "...BBHHBB.......",
    "....BBBB........",
    "................",
};

const char* const kLogo32Rec[32] = {
    "........HHHH....................",
    "........HXXH....................",
    "........HXXH....................",
    "........HHHH....................",
    "........HHHH.HHHHHHHH...........",
    "........HXXHHHXXXXXXHH..........",
    "........HXXHHXXHHHHXXH..........",
    "........HXXHHHHHHHHXXH..........",
    "........HXXHHHXXXXXXXH..........",
    "........HXXHHXXHHHHXXH..........",
    "........HXXHHXXH..HXXH..........",
    "....HHHHHXXHHXXH.HHXXH..........",
    "....HXXHHXXHHXXHHHXXXH..........",
    "....HXXXXXXHHHXXXXXXXH..........",
    "....HHXXXXHH.HXXXXXXHH..........",
    ".....HHHHHH..HHHHHHHH...........",
    ".............HHHH.HHHHHH........",
    ".............HBDH.HBBBDH........",
    ".............HDDH.HDDBDH........",
    ".............HHHH.HHHBDH........",
    "HHHH....HHHHHHHHH...HBDH........",
    "HBDH....HBDHDDBDH...HBDH........",
    "HBDHH..HHBDHHHBDH...HBDH........",
    "HDBDH..HBBDH.HBDH...HBDH........",
    "HHBDHHHHBDHH.HBDH...HBDH........",
    ".HDBDHHBBDH..HBDH...HBDH........",
    ".HHBDHHBDHH..HBDH...HBDH...BBBB.",
    "..HDBBBBDH...HBDH...HBDH..BHHHHB",
    "..HHBBBDHH.HHHBDHHHHHBDHHHBHHHHB",
    "...HDBBDH..HBBBBBDHBBBBBDHBHHHHB",
    "...HHDDHH..HDDDDDDHDDDDDDHBHHHHB",
    "....HHHH...HHHHHHHHHHHHHHH.BBBB.",
};

const char* const kLogo16Rec[16] = {
    "................",
    ".....HHHH.......",
    ".....HBBH.......",
    ".....HBBH.......",
    ".....HHHH.......",
    ".....HBBH.......",
    ".....HBBH.......",
    ".....HBBH.......",
    ".....HBBH.......",
    ".....HBBH.......",
    "...HHHBBH.......",
    "...HBHBBH...BBB.",
    "...HBBBBH..BHHHB",
    "...HHBBHH..BHHHB",
    "....HHHH...BHHHB",
    "............BBB.",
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
  if (size >= 32)
    blit(out, size, recording ? kLogo32Rec : kLogo32, 32, size / 32, p);
  else if (size >= 16)
    blit(out, size, recording ? kLogo16Rec : kLogo16, 16, size / 16, p);
  return out;
}

}  // namespace javil
