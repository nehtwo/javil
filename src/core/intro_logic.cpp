#include "core/intro_logic.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "core/dither.h"

namespace javil {

float ease_in_out(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

float ease_out(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  const float u = 1.0f - t;
  return 1.0f - u * u * u;
}

float load_progress(int64_t ms) {
  // (time share, progress) keyframes: two brief stalls read as real work.
  static constexpr float kKeys[][2] = {{0.00f, 0.00f}, {0.30f, 0.36f}, {0.42f, 0.39f},
                                       {0.72f, 0.74f}, {0.80f, 0.76f}, {1.00f, 1.00f}};
  const float t = std::clamp(float(ms) / float(kIntroLoadMs), 0.0f, 1.0f);
  for (size_t i = 1; i < std::size(kKeys); ++i) {
    if (t <= kKeys[i][0]) {
      const float a = kKeys[i - 1][0], b = kKeys[i][0];
      const float k = b > a ? (t - a) / (b - a) : 1.0f;
      return kKeys[i - 1][1] + (kKeys[i][1] - kKeys[i - 1][1]) * ease_in_out(k);
    }
  }
  return 1.0f;
}

float approach_hover(float hover, bool hovered, int dt_ms) {
  const float target = hovered ? 1.0f : 0.0f;
  const float k = std::clamp(float(std::max(dt_ms, 0)) / 90.0f, 0.0f, 1.0f);  // ~90 ms time constant
  const float next = hover + (target - hover) * k;
  return std::abs(next - target) < 0.004f ? target : next;
}

float scroll_scale(float hover, int64_t pulse_ms, bool animate) {
  hover = std::clamp(hover, 0.0f, 1.0f);
  float s = 1.0f + 0.08f * hover;
  if (animate) {
    const double phase = 2.0 * 3.14159265358979 * double(pulse_ms % kIntroPulsePeriodMs) / kIntroPulsePeriodMs;
    s += 0.02f * hover * float(std::sin(phase));
  }
  return s;
}

Size intro_window_size(Size work, int dot) {
  dot = std::max(dot, 1);
  double h = 0.88 * work.h, w = h * kArtW / kArtH;
  if (w > 0.92 * work.w) {
    w = 0.92 * work.w;
    h = w * kArtH / kArtW;
  }
  const int wi = std::max(dot, int(w) / dot * dot), hi = std::max(dot, int(h) / dot * dot);
  return {wi, hi};
}

int intro_logo_unit(int width, int word_w) {
  if (word_w <= 0) return 1;
  return std::max(1, int(std::floor(kLogoWidth * float(width) / float(word_w))));
}

ZoomState zoom_state(int64_t t, float end_scale) {
  const float u = std::clamp(float(t) / float(kIntroZoomMs), 0.0f, 1.0f);
  const float e = ease_in_out(u);
  ZoomState z;
  z.scale = 1.0f + (std::max(end_scale, 1.0f) - 1.0f) * e;
  z.travel = e;
  z.dissolve = ease_in_out(std::clamp(float(t - 150) / float(kIntroZoomMs - 400), 0.0f, 1.0f));
  return z;
}

float zoom_end_scale(int window_w, int logo_w) {
  if (logo_w <= 0) return 1.0f;
  return std::max(1.0f, 0.86f * float(window_w) / float(logo_w));
}

namespace {

// A fixed scatter of values per cell, for parchment grain and a ragged edge that stay put as the scroll opens.
uint32_t grain(int x, int y) {
  uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ 0x5bd1e995u;
  h ^= h >> 13;
  h *= 0x85ebca6bu;
  h ^= h >> 16;
  return h;
}

// Smooth value noise in 0..1 with features about `cell` cells across: the parchment's blotches.
float blotch(int x, int y, int cell) {
  const int gx = x / cell, gy = y / cell;
  const float fx = float(x - gx * cell) / float(cell), fy = float(y - gy * cell) / float(cell);
  auto v = [](int i, int j) { return float(grain(i * 7919 + 13, j * 104729 + 7) & 1023u) / 1023.0f; };
  const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  const float top = v(gx, gy) + (v(gx + 1, gy) - v(gx, gy)) * sx;
  const float bot = v(gx, gy + 1) + (v(gx + 1, gy + 1) - v(gx, gy + 1)) * sx;
  return top + (bot - top) * sy;
}

}  // namespace

int scroll_curl_width(int h, bool compact) {
  h = std::max(h, compact ? 8 : 12);
  return compact ? std::clamp(h / 5, 3, 8) : std::max(5, h / 4);
}

ScrollCells scroll_cells(float progress, int full_w, int h, bool compact) {
  ScrollCells s;
  progress = std::clamp(progress, 0.0f, 1.0f);
  h = std::max(h, compact ? 8 : 12);
  const int cw = scroll_curl_width(h, compact);
  const int m = compact ? 1 : std::max(1, h / 10);  // how far the curls stand out above and below the sheet
  const int outline = compact ? 0 : 1;              // outline rows beyond the first
  full_w = std::max(full_w, 2 * cw + 1);
  const int span = full_w - 2 * cw;
  const int rx = cw + int(std::lround(progress * float(span)));  // the moving (right) curl's left column
  s.w = rx + cw;
  s.h = h + 2;  // two rows of soft shadow underneath
  s.px.assign(size_t(s.w) * size_t(s.h), 0);
  enum { T = 0, B = 1, D = 2, L = 3 };
  auto put = [&](int x, int y, uint8_t c) {
    if (x >= 0 && y >= 0 && x < s.w && y < s.h) s.px[size_t(y) * size_t(s.w) + size_t(x)] = c;
  };
  auto light = [](int x, int y, float cover) { return dither_is_light(x, y, cover); };
  auto shadow = [&](int x, int y0) {
    if (light(x, y0, 0.4f)) put(x, y0, B);
    if (light(x, y0 + 1, 0.15f)) put(x, y0 + 1, B);
  };

  // The sheet between the curls. Its top and bottom edges wander a little and have nicks; inside the dark
  // outline the paper darkens toward the edge over a few rows, with grit, and the middle is blotchy parchment
  // with flecks. Beside each curl the sheet is in the curl's shadow.
  s.parchment_t = m;
  s.parchment_b = h - m;
  s.parchment_l = cw;
  s.parchment_r = rx;
  static constexpr float kTone[] = {0.0f, 0.0f, 0.12f, 0.25f, 0.38f, 0.48f};  // by distance from the edge
  static constexpr float kToneCompact[] = {0.0f, 0.45f, 0.68f};
  for (int x = cw - 2; x <= rx + 1; ++x) {
    const double fx = double(x);
    const int wave_t = int(std::lround(1.0 + 0.55 * std::sin(fx * 0.23) + 0.6 * std::sin(fx * 0.071 + 1.3)));
    const int wave_b = int(std::lround(1.0 + 0.55 * std::sin(fx * 0.19 + 2.1) + 0.6 * std::sin(fx * 0.083 + 0.4)));
    const int top = m + std::clamp(compact ? wave_t / 2 : wave_t, 0, 2) + (grain(x, 1) % 13 == 0 ? 1 : 0);
    const int bot = h - m - 1 - std::clamp(compact ? wave_b / 2 : wave_b, 0, 2) - (grain(x, 2) % 13 == 0 ? 1 : 0);
    const int from_curl = std::min(x - cw, rx - 1 - x);  // 0 right beside a curl
    for (int y = top; y <= bot; ++y) {
      const int edge = std::min(y - top, bot - y);
      const uint32_t g = grain(x, y);
      if (edge <= outline) {  // the outline: two cells, one when compact
        put(x, y, B);
        continue;
      }
      float cover;
      const float* tone = compact ? kToneCompact : kTone;
      const int bands = compact ? int(std::size(kToneCompact)) : int(std::size(kTone));
      if (edge < bands) {
        if (g % 6 == 0) {  // grit along the edge
          put(x, y, B);
          continue;
        }
        cover = tone[edge];
      } else {
        // A mid-toned, blotchy parchment; lighter when compact, so small text and icons stay clear on it.
        cover = compact ? 0.74f + 0.18f * blotch(x, y, 6) : 0.48f + 0.3f * blotch(x, y, std::max(4, h / 4));
        if (g % 31 == 0) {
          put(x, y, D);  // flecks
          continue;
        }
        if (g % 211 == 0) {
          put(x, y, B);
          continue;
        }
      }
      if (from_curl >= 0 && from_curl < 4) cover *= 0.55f + 0.12f * float(from_curl);
      put(x, y, light(x, y, cover) ? uint8_t(L) : uint8_t(D));
    }
    shadow(x, h);
  }

  // The curled ends: a roll a little taller than the sheet with rounded ends, shaded like a cylinder (dark on
  // its outer side, a bright stripe across the face), darker caps where the paper spirals, and the seam where
  // the sheet comes off the roll.
  auto curl = [&](int x0, bool left) {
    static constexpr float kFace[] = {0.0f, 0.1f, 0.22f, 0.36f, 0.52f, 0.72f, 0.58f, 0.46f, 0.36f, 0.3f};
    const int r = std::max(2, cw / 3);  // corner radius
    for (int y = 0; y < h; ++y) {
      for (int x = x0; x < x0 + cw; ++x) {
        const int i = left ? x - x0 : x0 + cw - 1 - x;  // 0 at the outer side
        const int dy = std::min(y, h - 1 - y);
        const int dx = std::min(x - x0, x0 + cw - 1 - x);
        if (dx < r && dy < r) {
          const int ex = r - 1 - dx, ey = r - 1 - dy;
          if (ex * ex + ey * ey > (r - 1) * (r - 1)) continue;  // outside the rounded corner
          if (ex * ex + ey * ey >= (r - 2) * (r - 2)) {
            put(x, y, B);
            continue;
          }
        }
        if (dx <= 1 && (x == x0 || x == x0 + cw - 1 || dx == 1) && (dx == 0 || dy >= r) ) {
          put(x, y, B);  // a two-cell outline down the sides
          continue;
        }
        if (dy <= 1 && dx >= 1) {
          put(x, y, B);  // and across the ends
          continue;
        }
        if (i == cw - 3) {  // the seam, on the sheet side
          put(x, y, (y % 3 == 0) ? uint8_t(B) : uint8_t(D));
          continue;
        }
        const int k = std::min(int(std::size(kFace)) - 1, (i - 1) * int(std::size(kFace)) / std::max(cw - 3, 1));
        float cover = kFace[std::max(k, 0)];
        if (dy <= 2) cover = std::min(cover, dy == 1 ? 0.25f : 0.5f);  // the spiral caps
        if (dy == 3 && i > 1 && i < cw - 4 && (x + y) % 4 == 0) {  // the curl of paper showing at the cap
          put(x, y, B);
          continue;
        }
        if (k <= 1) {  // the roll's outer side falls into the darkest colour
          put(x, y, light(x, y, k == 0 ? 0.35f : 0.75f) ? uint8_t(D) : uint8_t(B));
          continue;
        }
        put(x, y, light(x, y, cover) ? uint8_t(L) : uint8_t(D));
      }
    }
    for (int x = x0; x < x0 + cw; ++x) shadow(x, h);
  };
  curl(0, true);
  curl(rx, false);
  return s;
}

}  // namespace javil
