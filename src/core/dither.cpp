#include "core/dither.h"

#include <algorithm>
#include <cmath>

namespace javil {

float bayer_threshold(int x, int y) {
  static constexpr int kBayer4[4][4] = {
      {0, 8, 2, 10},
      {12, 4, 14, 6},
      {3, 11, 1, 9},
      {15, 7, 13, 5},
  };
  return (static_cast<float>(kBayer4[y & 3][x & 3]) + 0.5f) / 16.0f;
}

bool dither_is_light(int x, int y, float brightness) { return brightness > bayer_threshold(x, y); }

int dot_size_px(float scale) { return std::max(1, static_cast<int>(std::lround(3.0f * scale))); }

}  // namespace javil
