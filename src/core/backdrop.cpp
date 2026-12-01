#include "core/backdrop.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/dither.h"

namespace javil {

int ToneMap::tone(int x, int y) const {
  x = std::clamp(x, 0, w - 1);
  y = std::clamp(y, 0, h - 1);
  const size_t i = size_t(y) * size_t(w) + size_t(x);
  const uint8_t b = packed[i / 2];
  return (i % 2 == 0) ? (b >> 4) : (b & 0x0F);
}

std::optional<ToneMap> parse_tone_map(const void* data, size_t size) {
  const auto* p = static_cast<const uint8_t*>(data);
  if (!p || size < 8 || std::memcmp(p, "JTM1", 4) != 0) return std::nullopt;
  ToneMap t;
  t.w = p[4] | (p[5] << 8);
  t.h = p[6] | (p[7] << 8);
  if (t.w <= 0 || t.h <= 0) return std::nullopt;
  const size_t need = (size_t(t.w) * size_t(t.h) + 1) / 2;
  if (size - 8 < need) return std::nullopt;
  t.packed = p + 8;
  return t;
}

std::vector<uint8_t> backdrop_cells(const ToneMap& t, int cols, int rows, float strength) {
  if (cols <= 0 || rows <= 0) return {};
  std::vector<uint8_t> cells(size_t(cols) * size_t(rows), 0);
  if (t.w <= 0 || t.h <= 0 || !t.packed) return cells;
  // Cover: the larger of the two ratios fills the grid; the other axis overflows and is cropped evenly.
  const double s = std::max(double(cols) / t.w, double(rows) / t.h);
  const double ox = (t.w - cols / s) / 2.0, oy = (t.h - rows / s) / 2.0;
  for (int cy = 0; cy < rows; ++cy) {
    const int ty = int(std::floor(oy + (cy + 0.5) / s));
    for (int cx = 0; cx < cols; ++cx) {
      const int tx = int(std::floor(ox + (cx + 0.5) / s));
      const float ink = float(t.tone(tx, ty)) / 15.0f * strength;
      cells[size_t(cy) * size_t(cols) + size_t(cx)] = dither_is_light(cx, cy, ink) ? 1 : 0;
    }
  }
  return cells;
}

}  // namespace javil
