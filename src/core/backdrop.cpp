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
  // Cover: the larger of the two ratios fills the grid; the other axis overflows and is cropped evenly. Each cell
  // takes the average tone of the map pixels it covers (or the one under its centre when it is smaller than one).
  const double s = std::max(double(cols) / t.w, double(rows) / t.h);
  const double ox = (t.w - cols / s) / 2.0, oy = (t.h - rows / s) / 2.0;
  for (int cy = 0; cy < rows; ++cy) {
    const double sy0 = oy + cy / s, sy1 = oy + (cy + 1) / s;
    int y0 = int(std::floor(sy0)), y1 = int(std::ceil(sy1));
    if (y1 - y0 <= 1) y0 = y1 = int(std::floor((sy0 + sy1) / 2.0)), ++y1;
    for (int cx = 0; cx < cols; ++cx) {
      const double sx0 = ox + cx / s, sx1 = ox + (cx + 1) / s;
      int x0 = int(std::floor(sx0)), x1 = int(std::ceil(sx1));
      if (x1 - x0 <= 1) x0 = x1 = int(std::floor((sx0 + sx1) / 2.0)), ++x1;
      int sum = 0, n = 0;
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
          sum += t.tone(x, y);
          ++n;
        }
      const float ink = (n ? float(sum) / float(n) : 0.0f) / 15.0f * strength;
      cells[size_t(cy) * size_t(cols) + size_t(cx)] = dither_is_light(cx, cy, ink) ? 1 : 0;
    }
  }
  return cells;
}

std::vector<uint8_t> art_cells(const ToneMap& t, int x, int y, int cols, int rows, bool light_ground) {
  if (cols <= 0 || rows <= 0) return {};
  std::vector<uint8_t> cells(size_t(cols) * size_t(rows), 0);
  if (t.w <= 0 || t.h <= 0 || !t.packed) return cells;
  size_t i = 0;
  for (int cy = y; cy < y + rows; ++cy)
    for (int cx = x; cx < x + cols; ++cx) {
      const float tone = float(t.tone(kArtMapX + cx / 2, kArtMapY + cy / 2)) / 15.0f;
      cells[i++] = dither_is_light(cx, cy, light_ground ? tone * 0.9f : (1.0f - tone) * 0.85f) ? 1 : 0;
    }
  return cells;
}

}  // namespace javil
