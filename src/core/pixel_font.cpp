#include "core/pixel_font.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <utility>

namespace javil {
namespace {
constexpr uint8_t kGlyphs[][kPixelFontH] = {
#include "core/pixel_font.inc"
};
static_assert(std::size(kGlyphs) == 96);
}  // namespace

bool pixel_font_at(wchar_t c, int x, int y) {
  if (x < 0 || y < 0 || x >= kPixelFontW || y >= kPixelFontH) return false;
  const int i = c == L'—' ? 95 : c >= 32 && c < 127 ? int(c) - 32 : 0;
  return (kGlyphs[i][y] >> (kPixelFontW - 1 - x)) & 1;
}

std::vector<std::wstring> wrap_words(std::wstring_view text, size_t cols) {
  std::vector<std::wstring> lines;
  while (!text.empty()) {
    const size_t end = std::min(text.find(L' '), text.size());
    const std::wstring_view word = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    if (word.empty()) continue;
    if (lines.empty() || lines.back().size() + 1 + word.size() > cols) lines.emplace_back(word);
    else (lines.back() += L' ') += word;
  }
  return lines;
}

FittedText fit_text(std::wstring_view text, int w, int h, int most, bool with_ref) {
  FittedText f;
  for (int unit = std::max(most, 1); unit >= 1; --unit) {
    f.unit = unit;
    f.line_h = 13 * unit;
    f.ref_unit = (unit + 1) / 2;
    f.ref_h = with_ref ? 14 * f.ref_unit : 0;
    size_t cols = size_t(std::max(1, w / (kPixelFontW * unit)));
    f.lines = wrap_words(text, cols);
    // No narrower than that takes, so that the last line is not left with a word or two.
    while (cols > 1) {
      auto even = wrap_words(text, --cols);
      if (even.size() > f.lines.size()) break;
      f.lines = std::move(even);
    }
    size_t longest = 0;
    for (const auto& l : f.lines) longest = std::max(longest, l.size());
    f.w = int(longest) * kPixelFontW * unit;
    f.h = int(f.lines.size()) * f.line_h + f.ref_h;
    if (f.w <= w && f.h <= h) break;
  }
  return f;
}

}  // namespace javil
