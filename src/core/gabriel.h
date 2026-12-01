#pragma once
// Words of the angel Gabriel for the intro, from the Douay-Rheims Bible (Challoner revision, public domain):
// only what Gabriel himself says, with the verse it is from.
#include <cstdint>
#include <span>
#include <string_view>

namespace javil {

struct GabrielQuote {
  std::wstring_view text;
  std::wstring_view ref;  // e.g. "LUKE 1:28"
};

std::span<const GabrielQuote> gabriel_quotes();

// A quote index other than `current` (when there is more than one), chosen by `random`.
int next_quote(int current, int count, uint32_t random);

}  // namespace javil
