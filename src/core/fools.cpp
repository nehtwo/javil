#include "core/fools.h"

#include <algorithm>
#include <cmath>

#include "core/pixelart.h"  // bgra

namespace javil {
namespace {

// The print's own colours, as measured on it: paper, yellow, red, green, purple, ink.
constexpr Rgb kColours[] = {{206, 197, 166}, {199, 180, 116}, {202, 116, 78}, {118, 148, 114}, {138, 117, 118}, {38, 34, 30}};
constexpr uint32_t kYellow = bgra(kColours[1]), kInk = bgra(kColours[5]);

// "HA" after the same two letters of the print's caption, each with the gap after it.
constexpr int kHaW = 40, kHaH = 17;
constexpr const char* kHa[kHaH] = {
    "######...######.........######..........",
    ".##.#.....##.#..........#.##.#..........",
    ".##.#.....##.#...........#.##.#.........",
    ".##.#.....##.#...........#.##.#.........",
    ".##.#.....##.#...........#.##.#.........",
    ".##.#.....##.#..........#...##.#........",
    ".##.#.....##.#..........#...##.#........",
    ".##.#.....##.#..........#...##.#........",
    ".##.########.#..........#...##.#........",
    ".##.#.....##.#.........#.....##.#.......",
    ".##.#.....##.#.........########.#.......",
    ".##.#.....##.#.........#.....##.#.......",
    ".##.#.....##.#........#.......##.#......",
    ".##.#.....##.#........#.......##.#......",
    ".##.#.....##.#........#.......##.#......",
    ".##.#.....##.#.......#.........##.#.....",
    "######...######....#####...########.....",
};
constexpr int kHaPerSecond = 60;  // design px

}  // namespace

bool FoolsClicks::click(uint64_t now_ms) {
  n_ = n_ > 0 && now_ms - last_ <= kFoolsPauseMs ? n_ + 1 : 1;
  last_ = now_ms;
  if (n_ < kFoolsClicks) return false;
  n_ = 0;
  return true;
}

FoolsPlace fools_place(int client_w, int client_h, float scale) {
  constexpr int kBeside = 16;  // at least this much of the window on every side, to click on
  const float s = std::min({scale, float(client_w) / float(kFoolsW + 2 * kBeside), float(client_h) / float(kFoolsH + 2 * kBeside)});
  if (s <= 0) return {};
  const int w = int(std::lround(kFoolsW * s)), h = int(std::lround(kFoolsH * s));
  const int l = (client_w - w) / 2, t = (client_h - h) / 2;
  return {{l, t, l + w, t + h}, s};
}

std::vector<uint32_t> fools_picture(const ToneMap& t) {
  if (t.w != kFoolsW || t.h != kFoolsH) return {};
  std::vector<uint32_t> px;
  px.reserve(size_t(t.w) * size_t(t.h));
  for (int y = 0; y < t.h; ++y)
    for (int x = 0; x < t.w; ++x) px.push_back(bgra(kColours[std::min(t.tone(x, y), 5)]));
  return px;
}

std::vector<uint32_t> fools_strip(uint64_t ms) {
  const int w = kFoolsStrip.w(), h = kFoolsStrip.h(), top = (h - kHaH) / 2;
  const int gone = int(ms * kHaPerSecond / 1000 % kHaW);
  std::vector<uint32_t> px(size_t(w) * size_t(h), kYellow);
  for (int y = 0; y < kHaH; ++y)
    for (int x = 0; x < w; ++x)
      if (kHa[y][(x + gone) % kHaW] == '#') px[size_t(top + y) * size_t(w) + size_t(x)] = kInk;
  return px;
}

}  // namespace javil
