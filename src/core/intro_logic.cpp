#include "core/intro_logic.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "core/dither.h"
#include "core/gabriel.h"  // next_quote
#include "core/wordmark.h"

namespace javil {

namespace {
constexpr std::wstring_view kSceneNames[] = {L"arch", L"press", L"light", L"altarpiece", L"spoken", L"manuscript", L"dust"};
}

std::wstring_view intro_scene_name(IntroScene s) { return kSceneNames[size_t(s)]; }

std::optional<IntroScene> parse_intro_scene(std::wstring_view s) {
  for (size_t i = 0; i < std::size(kSceneNames); ++i)
    if (kSceneNames[i] == s) return IntroScene(i);
  return std::nullopt;
}

IntroScene next_intro_scene(int last, uint32_t random) {
  return random % 25 == 0 ? IntroScene::Dust : IntroScene(next_quote(last, kPlateCount, random / 25));
}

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

int intro_dot(int window_w) { return std::max(1, int(std::lround(float(window_w) / 452.0f))); }

IntroPlaces intro_places(int h) {
  const auto at = [&](float share) { return int(std::lround(share * float(h))); };
  return {at(kDustLogoTop), at(kDustTabletTop)};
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

// Smooth value noise in 0..1 with features about `cell` cells across: the stone's blotches.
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

double frame_wait_ms(double hz, double least_ms) {
  const double one = 1000.0 / (hz >= 20 && hz <= 1000 ? hz : 60.0);  // 0 and 1 stand for "the default"
  return (std::max(1.0, std::ceil(least_ms / one - 0.05)) - 0.5) * one;
}

}  // namespace javil
