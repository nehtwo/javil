#pragma once
// The crosses, the Alpha and the Omega. The tray picks one for as long as it runs: it is the Settings window's close
// button, and small copies of it dim the screen while an area or window is being picked.
#include <cstdint>
#include <string_view>

namespace javil {

inline constexpr int kSymbolCount = 18;
inline constexpr int kSymbol = 29, kSymbolSmall = 17;  // pixels across, the big drawing and the small one

// True where symbol `s` is inked. Outside the drawing false; an unknown symbol is the first, the Maltese cross.
bool symbol_at(int s, int x, int y);        // kSymbol x kSymbol
bool symbol_small_at(int s, int x, int y);  // kSymbolSmall x kSymbolSmall

// A symbol other than `last` (-1: none yet), chosen by `random`.
int next_symbol(int last, uint32_t random);
// "0".."17"; anything else -1.
int parse_symbol(std::wstring_view s);

}  // namespace javil
