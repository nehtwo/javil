#include "core/backdrop.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/art_motion.h"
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

namespace {

// How a map covers a grid: the larger of the two ratios fills it, the other axis overflows and is cropped evenly.
struct Cover {
  double s, ox, oy;
  Cover(int w, int h, int cols, int rows)
      : s(std::max(double(cols) / w, double(rows) / h)), ox((w - cols / s) / 2.0), oy((h - rows / s) / 2.0) {}
};

// A cell takes the average tone (0..1) of the map pixels it covers, or the one under its centre when it is smaller
// than one.
template <class Tone>
uint8_t cover_cell(const Cover& c, int cx, int cy, float strength, const Tone& tone) {
  const auto span = [&](double from, int cell, int& a, int& b) {
    const double v0 = from + cell / c.s, v1 = from + (cell + 1) / c.s;
    a = int(std::floor(v0)), b = int(std::ceil(v1));
    if (b - a <= 1) a = b = int(std::floor((v0 + v1) / 2.0)), ++b;
  };
  int x0, x1, y0, y1;
  span(c.ox, cx, x0, x1);
  span(c.oy, cy, y0, y1);
  float sum = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) sum += tone(x, y);
  const int n = (x1 - x0) * (y1 - y0);
  return dither_is_light(cx, cy, n > 0 ? sum / float(n) * strength : 0.0f) ? 1 : 0;
}

uint8_t art_cell(float tone, int cx, int cy, bool light_ground) {
  return dither_is_light(cx, cy, light_ground ? tone * 0.9f : (1.0f - tone) * 0.85f) ? 1 : 0;
}

}  // namespace

std::vector<uint8_t> backdrop_cells(const ToneMap& t, int cols, int rows, float strength) {
  if (cols <= 0 || rows <= 0) return {};
  std::vector<uint8_t> cells(size_t(cols) * size_t(rows), 0);
  if (t.w <= 0 || t.h <= 0 || !t.packed) return cells;
  const Cover c(t.w, t.h, cols, rows);
  const auto tone = [&](int x, int y) { return float(t.tone(x, y)) / 15.0f; };
  size_t i = 0;
  for (int cy = 0; cy < rows; ++cy)
    for (int cx = 0; cx < cols; ++cx) cells[i++] = cover_cell(c, cx, cy, strength, tone);
  return cells;
}

std::vector<uint8_t> art_cells(const ToneMap& t, int x, int y, int cols, int rows, bool light_ground) {
  if (cols <= 0 || rows <= 0) return {};
  std::vector<uint8_t> cells(size_t(cols) * size_t(rows), 0);
  if (t.w <= 0 || t.h <= 0 || !t.packed) return cells;
  size_t i = 0;
  for (int cy = y; cy < y + rows; ++cy)
    for (int cx = x; cx < x + cols; ++cx)
      cells[i++] = art_cell(float(t.tone(kArtMapX + cx, kArtMapY + cy)) / 15.0f, cx, cy, light_ground);
  return cells;
}

void move_art_cells(std::vector<uint8_t>& cells, const ArtMotion& a, int x, int y, int cols, int rows, bool light_ground) {
  if (cols <= 0 || rows <= 0 || cells.size() != size_t(cols) * size_t(rows)) return;
  const RectI b = ArtMotion::kBox;
  for (int cy = std::max(y, b.t - kArtMapY); cy < std::min(y + rows, b.b - kArtMapY); ++cy)
    for (int cx = std::max(x, b.l - kArtMapX); cx < std::min(x + cols, b.r - kArtMapX); ++cx)
      cells[size_t(cy - y) * size_t(cols) + size_t(cx - x)] = art_cell(a.tone(kArtMapX + cx, kArtMapY + cy), cx, cy, light_ground);
}

void move_backdrop_cells(std::vector<uint8_t>& cells, const ArtMotion& a, int cols, int rows, float strength) {
  if (cols <= 0 || rows <= 0 || cells.size() != size_t(cols) * size_t(rows)) return;
  const RectI b = ArtMotion::kBox;
  const Cover c(a.w(), a.h(), cols, rows);
  const auto first = [&](int v, double from, int all) { return std::clamp(int(std::floor((v - from) * c.s)) - 1, 0, all); };
  const auto last = [&](int v, double from, int all) { return std::clamp(int(std::ceil((v - from) * c.s)) + 1, 0, all); };
  const auto tone = [&](int x, int y) { return a.tone(x, y); };
  for (int cy = first(b.t, c.oy, rows); cy < last(b.b, c.oy, rows); ++cy)
    for (int cx = first(b.l, c.ox, cols); cx < last(b.r, c.ox, cols); ++cx)
      cells[size_t(cy) * size_t(cols) + size_t(cx)] = cover_cell(c, cx, cy, strength, tone);
}

}  // namespace javil
