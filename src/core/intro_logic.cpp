#include "core/intro_logic.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "core/dither.h"
#include "core/wordmark.h"

namespace javil {

IntroScene next_intro_scene(uint32_t random) { return random % 25 == 0 ? IntroScene::Dust : IntroScene::Annunciation; }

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

int intro_dot(int window_w) { return std::max(1, int(std::lround(float(window_w) / 452.0f))); }

int intro_art_dot(int window_w, IntroScene scene) {
  if (scene == IntroScene::Dust) return intro_dot(window_w);
  return std::max(1, int(std::lround(float(window_w) / float(kArtW))));
}

IntroPlaces intro_places(int w, int h, int logo_h, IntroScene scene) {
  const auto at = [&](float share) { return int(std::lround(share * float(h))); };
  IntroPlaces p;
  const int qw = int(std::lround(kQuoteWidth * float(w))), qh = at(kQuoteHeight);
  p.quote = {w / 2 - qw / 2, at(kQuoteCenterY) - qh / 2, w / 2 - qw / 2 + qw, at(kQuoteCenterY) - qh / 2 + qh};
  const bool dust = scene == IntroScene::Dust;
  p.logo_t = dust ? at(kDustLogoTop) : at(kLogoBottom) - logo_h;
  p.scroll_t = at(dust ? kDustTabletTop : kScrollTop);
  return p;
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

int intro_logo_unit(int width, int word_w, float share) {
  if (word_w <= 0) return 1;
  return std::max(1, int(std::floor(share * float(width) / float(word_w))));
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
  s.h = compact ? h + 2 : h;  // two rows of soft shadow underneath a compact one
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

namespace {

float ramp(float a, float b, float x) { return ease_in_out((x - a) / (b - a)); }

}  // namespace

int tablet_dot(int window_w, int art_dot) {
  int dot = std::max(art_dot, 1);
  while (dot > 1 && int(kDustTabletWidth * float(window_w) / float(dot)) < kTabletMinCells) --dot;
  return dot;
}

TabletCells tablet_cells(const TabletLook& look, int w, int h) {
  TabletCells t;
  t.w = w = std::max(w, 24);
  t.h = h = std::max(h, 14);
  t.px.assign(size_t(w) * size_t(h), 0);
  enum : uint8_t { None = 0, Ink = 1, Stone = 2 };
  const float progress = std::clamp(look.progress, 0.0f, 1.0f), word_shown = std::clamp(look.word, 0.0f, 1.0f);
  const float hover = std::clamp(look.hover, 0.0f, 1.0f), press = std::clamp(look.press, 0.0f, 1.0f);
  // What has been carved so far, with a dithered edge a few cells wide.
  const float cut = progress * float(w + 16);
  auto put = [&](int x, int y, uint8_t c) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    if (progress < 1.0f && !dither_is_light(x + look.ox, y + look.oy, (cut - float(x)) / 16.0f)) return;
    t.px[size_t(y) * size_t(w) + size_t(x)] = c;
  };
  auto inked = [&](int x, int y, float tone) { return dither_is_light(x + look.ox, y + look.oy, tone); };

  // Everything is in proportion to the height; the wear too, so it looks the same at every size.
  const float unit = float(h) / 87.0f;
  auto worn = [&](int x, int y, int cell, int sx, int sy) {
    const int c = std::max(2, int(std::lround(float(cell) * unit)));
    return blotch(x + sx * c, y + sy * c, c);
  };
  const int l = 4, tp = 4, r = w - 9, b = h - 9;  // leaves room for the shadow
  const float notch = 11.0f * unit;
  // Depth into the stone's outline (negative outside): a slab with scooped corners, its edges worn and chipped.
  auto depth_at = [&](int x, int y) {
    float d = float(std::min({x - l, r - x, y - tp, b - y}));
    for (int cx : {l, r})
      for (int cy : {tp, b}) d = std::min(d, std::hypot(float(x - cx), float(y - cy)) - notch);
    d += ((worn(x, y, 37, 9, 9) - 0.58f) * 7.0f + (worn(x, y, 12, 9, 9) - 0.5f) * 4.5f + (worn(x, y, 5, 17, 9) - 0.5f) * 2.0f) * unit;
    const float chip = worn(x, y, 10, 11, 15);
    if (chip > 0.78f) d -= (chip - 0.78f) * 20.0f * unit;
    return d;
  };
  constexpr int kPad = 3;
  const int dw = w + 2 * kPad;
  std::vector<float> depth(size_t(dw) * size_t(h + 2 * kPad));
  for (int y = -kPad; y < h + kPad; ++y)
    for (int x = -kPad; x < w + kPad; ++x) depth[size_t(y + kPad) * size_t(dw) + size_t(x + kPad)] = depth_at(x, y);
  auto at = [&](int x, int y) {
    x = std::clamp(x, -kPad, w + kPad - 1), y = std::clamp(y, -kPad, h + kPad - 1);
    return depth[size_t(y + kPad) * size_t(dw) + size_t(x + kPad)];
  };

  // It stands out from the stone (further when pointed at) or, pressed, lies as deep below it.
  const float relief = (1.0f + 0.5f * hover) * (1.0f - press) - press;
  const float bevel = std::max(1.5f, 7.5f * unit);
  const int shadow = int(std::ceil(4.5f * unit * std::abs(relief)));
  auto height = [&](int x, int y) { return ramp(-0.5f, bevel, at(x, y)); };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float d = at(x, y);
      float tone = 0.0f;
      const float gx = (height(x + 1, y) - height(x - 1, y)) * bevel / 2.0f;
      const float gy = (height(x, y + 1) - height(x, y - 1)) * bevel / 2.0f;
      const float away = -(0.55f * gx + 0.83f * gy) * relief;  // > 0 where it faces away from the light
      if (d > -1.0f) {
        tone += away > 0.0f ? 0.75f * away : -0.10f * away;
        if (std::abs(d - 10.5f * unit) < 0.75f) tone += worn(x, y, 7, 9, 9) > 0.25f ? 0.62f : 0.2f;  // a cut line follows the edge
        if (relief < 0.0f && d > 0.0f) tone -= 0.10f * relief;
      }
      if (std::abs(d) < 0.8f) tone += away < 0.0f ? 0.55f : 0.8f;
      // Its shadow on the stone or, sunk, the stone's on it.
      if ((d > 0.0f) == (relief < 0.0f))
        for (int i = 1; i <= shadow + (relief < 0.0f ? 2 : 0); ++i) {
          if ((at(x - int(std::lround(0.8f * float(i))), y - i) > 0.0f) == (d > 0.0f)) continue;
          tone += relief > 0.0f ? 0.85f - 0.55f * float(i) / float(shadow + 1)
                                : (0.95f - 0.8f * float(i) / float(shadow + 3)) * std::min(1.0f, -1.5f * relief);
          break;
        }
      const float crack = float(r) - 66.0f * unit + (worn(3, y, 9, 9, 9) - 0.5f) * 9.0f * unit + 0.5f * float(y - tp);
      if (d > 0.0f && float(y - tp) < 17.0f * unit && std::abs(float(x) - crack) < 0.75f) tone += 0.8f;
      // The picture's plants grow over its edge; the middle is bare.
      if (inked(x, y, tone)) put(x, y, Ink);
      else if (d > 11.5f * unit) put(x, y, Stone);
    }

  // The words, inside the cut line, as large as fits in half steps of a cell to a font pixel. They go in with the slab.
  const PixelWord& word = memento_word();
  const int move = int(std::lround(2.0f * press)), rim = 2 * int(std::lround(10.5f * unit)) + 2;
  float size = std::min(float(r - l - rim) / float(word.width()), float(b - tp - rim + 2) / float(word.rows));
  if (size >= 1.0f) size = std::floor(2.0f * size) / 2.0f;
  t.word_w = std::max(1, int(size * float(word.width())));
  t.word_h = std::max(1, int(size * float(word.rows)));
  t.word_l = (l + r - t.word_w) / 2 + move;
  t.word_t = (tp + b - t.word_h) / 2 + move;
  const std::vector<uint8_t> letters = carved_cells(word, t.word_w, t.word_h, t.word_l + look.ox, t.word_t + look.oy);
  const float solid = std::max(hover, press);  // the cuts darken when it is pointed at
  for (int y = 0; y < t.word_h; ++y)
    for (int x = 0; x < t.word_w; ++x) {
      if (!word.at(x * word.width() / t.word_w, y * word.rows / t.word_h)) continue;
      const int px = t.word_l + x, py = t.word_t + y;
      if (word_shown < 1.0f && !inked(px, py, word_shown)) continue;
      const bool ink = letters[size_t(y) * size_t(t.word_w) + size_t(x)] || solid >= 1.0f || inked(px, py, solid);
      put(px, py, ink ? uint8_t(Ink) : uint8_t(Stone));
    }
  return t;
}

int cut_word_dot(int unit, int art_dot) {
  int dot = std::max(art_dot, 1);
  while (dot > 1 && 2 * unit < 5 * dot) --dot;
  return dot;
}

CutCells cut_word_cells(const PixelWord& word, int cols, int rows, int ox, int oy) {
  CutCells c;
  if (cols <= 0 || rows <= 0 || word.rows <= 0) return c;
  // Everything is in proportion to a font pixel, `per` cells across.
  const float per = float(cols) / float(word.width()), unit = per / 3.4f;
  c.pad = std::max(3, int(std::lround(12.0f * unit)));
  const int w = c.w = cols + 2 * c.pad, h = c.h = rows + 2 * c.pad;
  const size_t n = size_t(w) * size_t(h);
  c.px.assign(n, 0);
  auto cell = [&](int x, int y) { return size_t(std::clamp(y, 0, h - 1)) * size_t(w) + size_t(std::clamp(x, 0, w - 1)); };

  // The distance into the letters (negative outside), smoothed so that the font's square pixels run into curves.
  std::vector<uint8_t> in(n, 0);
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < cols; ++x) in[cell(x + c.pad, y + c.pad)] = word.at(x * word.width() / cols, y * word.rows / rows);
  struct Step { float d; int x, y; };
  std::vector<Step> steps;
  const int reach = c.pad;
  for (int y = -reach; y <= reach; ++y)
    for (int x = -reach; x <= reach; ++x)
      if (x || y) steps.push_back({std::hypot(float(x), float(y)), x, y});
  std::sort(steps.begin(), steps.end(), [](const Step& a, const Step& b) { return a.d < b.d; });
  std::vector<float> depth(n), tmp(n);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const bool inside = in[cell(x, y)] != 0;
      float d = float(reach);
      for (const Step& s : steps) {
        const int nx = x + s.x, ny = y + s.y;
        const bool there = nx >= 0 && ny >= 0 && nx < w && ny < h && in[cell(nx, ny)];
        if (there != inside) { d = s.d - 0.5f; break; }
      }
      depth[cell(x, y)] = inside ? d : -d;
    }
  const float sigma = 0.42f * per;
  const int r = int(3.0f * sigma) + 1;
  std::vector<float> k;
  float sum = 0.0f;
  for (int i = -r; i <= r; ++i) k.push_back(std::exp(-float(i * i) / (2.0f * sigma * sigma))), sum += k.back();
  auto blur = [&](const std::vector<float>& from, std::vector<float>& to, int dx, int dy) {
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        float v = 0.0f;
        for (int i = -r; i <= r; ++i) v += k[size_t(i + r)] * from[cell(x + i * dx, y + i * dy)];
        to[cell(x, y)] = v / sum;
      }
  };
  blur(depth, tmp, 1, 0);
  blur(tmp, depth, 0, 1);

  // The weather has rounded and chipped the edges.
  auto worn = [&](int x, int y, int size) { return blotch(x, y, std::max(2, int(std::lround(float(size) * unit)))); };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      float& d = depth[cell(x, y)];
      d += (0.3f + (worn(x + 31, y + 17, 23) - 0.5f) * 1.6f + (worn(x + 7, y + 90, 9) - 0.5f) * 1.6f + (worn(x + 50, y + 3, 4) - 0.5f) * 1.3f) * unit;
      const float chip = worn(x + 91, y + 44, 8);
      if (chip > 0.8f && d < 3.0f * unit) d += (chip - 0.8f) * 9.0f * unit;
    }
  auto at = [&](int x, int y) { return depth[cell(x, y)]; };

  // Sunk: the light comes from the upper left, as on the slab, so those sides throw their shadow onto the face.
  const int shadow = std::max(2, int(std::lround(4.0f * unit)));
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float d = at(x, y);
      float tone = 0.0f;
      if (d > 0.0f) {
        tone = 0.56f + (worn(x + 3, y + 8, 11) - 0.5f) * 0.42f + (worn(x, y, 4) - 0.5f) * 0.28f;
        for (int i = 1; i <= shadow; ++i) {
          if (at(x - int(std::lround(0.8f * float(i))), y - i) > 0.0f) continue;
          tone += 1.0f - 0.68f * float(i) / float(shadow);
          break;
        }
      } else {
        // Grime where the rain runs out of the cuts; scattered, never in rows. What they enclose stays clean.
        const int step = std::max(1, int(std::lround(2.5f * unit)));
        const float below = std::max({at(x, y - step), at(x, y - 2 * step), at(x, y - 3 * step)});
        const float under = std::max({at(x, y + step), at(x, y + 2 * step), at(x, y + 4 * step)});
        const float dirt = 0.65f * worn(x + 60, y + 21, 14) + 0.35f * worn(x + 5, y + 70, 5);
        const float grime = std::max(0.0f, dirt - 0.42f) *
                            (0.30f * ramp(-3.0f * unit, 0.0f, d) + 0.55f * ramp(-3.0f * unit, unit, below)) * ramp(unit, -2.0f * unit, under);
        if (float(grain(x + ox, y + oy) & 1023u) / 1024.0f < 1.2f * grime) tone = 1.0f;
      }
      if (std::abs(d) < 0.8f) {
        const float shade = 0.6f * (at(x + 1, y) - at(x - 1, y)) + 0.8f * (at(x, y + 1) - at(x, y - 1));
        tone += shade > 0.0f ? 0.8f : 0.42f;
      }
      c.px[cell(x, y)] = dither_is_light(x - c.pad + ox, y - c.pad + oy, tone);
    }
  return c;
}

void TabletPress::up(bool over) {
  if (held && over) chosen = true;
  held = false;
}

void TabletPress::step(bool over, int dt_ms, bool animate) {
  const float to = target(over), by = animate ? float(std::max(dt_ms, 0)) / float(kIntroPressMs) : 1.0f;
  amount = to > amount ? std::min(to, amount + by) : std::max(to, amount - by);
}

}  // namespace javil
