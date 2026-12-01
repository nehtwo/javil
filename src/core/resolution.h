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
  Quality quality = Quality::Standard;  // kept through every step-down
};

// Widest H.264 output hardware encoders commonly take; a step-down never produces a wider one.
inline constexpr int kMaxEncodeWidth = 4096;

int cap_height(ResolutionCap cap);  // 0 for Original
Size output_size(Size src, ResolutionCap cap);
// Bits per pixel per frame: 0.12 Standard, 0.20 High, 0.32 Max; clamped to 4..100 Mbps.
uint32_t bitrate_for(Size out, int fps, Quality q);
// The choice after `current` when the encoder refuses it: the next lower height cap (and never wider than
// kMaxEncodeWidth), else the width alone brought down to kMaxEncodeWidth, else the next lower frame rate. Every step
// is strictly smaller, so the ladder ends. nullopt at the bottom.
std::optional<EncodeChoice> next_step_down(Size src, EncodeChoice current);
// Both sides rounded down to a multiple of 16 (some AMD and Intel encoders need it); a side under 16 keeps its size.
Size align16_down(Size s);
std::vector<int> fps_choices(int max_refresh_hz);
RectI fit_rect(Size content, Size box);

}  // namespace javil
