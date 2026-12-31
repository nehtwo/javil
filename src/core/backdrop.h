#pragma once
// The Settings window's background art: a 4-bit tone map (res/backdrop.bin, made by scripts/make-backdrop.ps1) that
// is dithered into the theme's base and dither colours at paint time, so it follows the theme.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace javil {

struct ToneMap {
  int w = 0, h = 0;
  const uint8_t* packed = nullptr;  // w*h tones, two per byte, high nibble first; not owned
  int tone(int x, int y) const;     // 0 (bare paper) .. 15 (solid ink); clamps x and y into the map
};

// Reads "JTM1", width and height (u16 little-endian), then the packed tones. Nothing when the data is malformed.
std::optional<ToneMap> parse_tone_map(const void* data, size_t size);

// One flag per cell of a cols x rows grid, row by row: 1 where the cell takes the ink colour. The art covers the
// grid (scaled to fill it, centred, the overflow cropped); a cell is inked when its tone times `strength` (0..1)
// beats the cell's Bayer threshold.
std::vector<uint8_t> backdrop_cells(const ToneMap& t, int cols, int rows, float strength);

// The Settings window's picture: one cell is one design px, 2 x 2 cells to a map pixel, and the window's inner top-left
// cell shows map pixel (kArtMapX, kArtMapY). Returns cells x..x+cols, y..y+rows of that one big grid, so two regions
// drawn apart still show one picture and one dither pattern. `light_ground`: the ink is darker than the ground and
// follows the tone; otherwise it is lighter and fills where the tone does not, so faces stay light either way.
inline constexpr int kArtMapX = 36, kArtMapY = 301;
std::vector<uint8_t> art_cells(const ToneMap& t, int x, int y, int cols, int rows, bool light_ground);

}  // namespace javil
