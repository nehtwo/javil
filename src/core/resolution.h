#pragma once
#include <cstdint>
#include <optional>
#include <vector>

#include "core/settings.h"

namespace javil {

struct Size {
  int w, h;
  bool operator==(const Size&) const = default;
};

// Right/bottom exclusive.
struct RectI {
  int l, t, r, b;
  int w() const { return r - l; }
  int h() const { return b - t; }
  bool operator==(const RectI&) const = default;
};

struct EncodeChoice {
  Size out;
  int fps;
};

int cap_height(ResolutionCap cap);  // 0 for Original
Size output_size(Size src, ResolutionCap cap);
uint32_t bitrate_for(Size out, int fps);
std::optional<EncodeChoice> next_step_down(Size src, EncodeChoice current);
std::vector<int> fps_choices(int max_refresh_hz);
RectI fit_rect(Size content, Size box);

}  // namespace javil
