#include "core/resolution.h"

#include <algorithm>
#include <cmath>

namespace javil {

int cap_height(ResolutionCap cap) {
  switch (cap) {
    case ResolutionCap::P2160: return 2160;
    case ResolutionCap::P1440: return 1440;
    case ResolutionCap::P1080: return 1080;
    case ResolutionCap::P720: return 720;
    case ResolutionCap::P480: return 480;
    case ResolutionCap::Original: break;
  }
  return 0;
}

std::optional<int> migrated_bitrate_mbps(std::wstring_view key, ResolutionCap cap, int fps, Size monitor) {
  double bpp;
  if (key == L"standard") bpp = 0.12;
  else if (key == L"high") bpp = 0.20;
  else if (key == L"max") bpp = 0.32;
  else return std::nullopt;
  Size size{int(std::lround(cap_height(cap) * 16.0 / 9.0)), cap_height(cap)};  // 854 x 480 for 480
  if (cap == ResolutionCap::Original) size = monitor.w > 0 && monitor.h > 0 ? monitor : Size{1920, 1080};
  const double mbps = double(size.w) * double(size.h) * double(fps) * bpp / 1e6;
  return clamp_bitrate_mbps(int(std::lround(std::min(mbps, 1000.0))));
}

static int even_min2(int v) { return std::max(2, v & ~1); }

Size output_size(Size src, ResolutionCap cap) {
  int c = cap_height(cap);
  int w = src.w, h = src.h;
  if (c != 0 && src.h > c) {
    h = c;
    w = (int)((long long)src.w * c / src.h);
  }
  return {even_min2(w), even_min2(h)};
}

// `src` scaled to fit inside `box` (aspect kept, never upscaled), even, at least 2x2.
static Size fit_within(Size src, Size box) {
  long long w = src.w, h = src.h;
  if (w > box.w) {
    h = h * box.w / w;
    w = box.w;
  }
  if (h > box.h) {
    w = w * box.h / std::max(h, 1LL);
    h = box.h;
  }
  return {even_min2(int(w)), even_min2(int(h))};
}

std::optional<EncodeChoice> next_step_down(Size src, EncodeChoice current) {
  static const ResolutionCap caps[] = {ResolutionCap::P2160, ResolutionCap::P1440, ResolutionCap::P1080,
                                       ResolutionCap::P720, ResolutionCap::P480};
  for (ResolutionCap c : caps) {
    if (cap_height(c) < current.out.h)
      return EncodeChoice{fit_within(output_size(src, c), {kMaxEncodeWidth, cap_height(c)}), current.fps, current.bitrate_mbps};
  }
  if (current.out.w > kMaxEncodeWidth)  // a wide strip: no height step left, so the width comes down
    return EncodeChoice{fit_within(src, {kMaxEncodeWidth, current.out.h}), current.fps, current.bitrate_mbps};
  static const int steps[] = {120, 60, 30, 24};
  for (int f : steps) {
    if (f < current.fps) return EncodeChoice{current.out, f, current.bitrate_mbps};
  }
  return std::nullopt;
}

Size align16_down(Size s) {
  auto side = [](int v) { return v >= 16 ? v & ~15 : even_min2(v); };
  return {side(s.w), side(s.h)};
}

std::vector<int> fps_choices(int max_refresh_hz) {
  // 24, 30 and 60 are always offered (a 60 fps clip of a slower display just repeats frames); 120 needs >= 120 Hz.
  std::vector<int> v{24, 30, 60};
  if (max_refresh_hz >= 120) v.push_back(120);
  return v;
}

RectI fit_rect(Size content, Size box) {
  if (content.w <= 0 || content.h <= 0 || box.w <= 0 || box.h <= 0) return {0, 0, 0, 0};
  int w, h;
  if ((long long)content.w * box.h > (long long)content.h * box.w) {
    w = box.w;
    h = (int)((long long)content.h * box.w / content.w);
  } else {
    h = box.h;
    w = (int)((long long)content.w * box.h / content.h);
  }
  int l = (box.w - w) / 2, t = (box.h - h) / 2;
  return {l, t, l + w, t + h};
}

}  // namespace javil
