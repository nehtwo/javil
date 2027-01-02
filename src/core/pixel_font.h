#pragma once
// Departure Mono at its own 11 px, as pixels: what the intro's pictures set their words in, whole cells to a font pixel.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace javil {

inline constexpr int kPixelFontW = 7, kPixelFontH = 14;  // a character's box; the baseline is 11 down

// True where `c` is inked. Printable ASCII and the em dash; anything else is blank.
bool pixel_font_at(wchar_t c, int x, int y);

// Words in lines of at most `cols` characters; a longer word stands alone.
std::vector<std::wstring> wrap_words(std::wstring_view text, size_t cols);

// `text` and, under it, the verse it is from, in a box of w x h cells: as many cells to a font pixel as fit, at most `most`,
// in lines of about one length.
struct FittedText {
  std::vector<std::wstring> lines;
  int unit = 1, line_h = 13;          // of the text
  int ref_unit = 1, ref_h = 0;        // of the verse; ref_h 0: it is not part of the block
  int w = 0, h = 0;                   // the block
};
FittedText fit_text(std::wstring_view text, int w, int h, int most, bool with_ref);

}  // namespace javil
