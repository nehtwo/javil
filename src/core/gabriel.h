#pragma once
// Words of the angel Gabriel for the intro, and the short lines beside Settings' wordmark, from the Douay-Rheims Bible (Challoner revision, public domain):
// for the intro only what Gabriel himself says, with the verse it is from.
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace javil {

struct GabrielQuote {
  std::wstring_view text;
  std::wstring_view ref;  // e.g. "LUKE 1:28"; empty: not from the Bible
};

std::span<const GabrielQuote> gabriel_quotes();

// A quote index other than `current` (when there is more than one), chosen by `random`.
int next_quote(int current, int count, uint32_t random);

// The line beside Settings' wordmark, one for as long as the tray runs: something Gabriel says, a verse about being watched over or, rarely, breakfast.
inline constexpr int kHeaderLineCount = 19;
inline constexpr int kBreakfastLine = kHeaderLineCount - 1;
const GabrielQuote& header_line(int i);
// It in speech marks with its verse, in lines of at most `cols` characters.
std::vector<std::wstring> header_text(int i, size_t cols);
// Another line than `last` (-1: none yet); breakfast for one in 50 values of `random`.
int next_header_line(int last, uint32_t random);
// The index in `s`, or -1 when it is not one.
int parse_header_line(std::wstring_view s);

}  // namespace javil
