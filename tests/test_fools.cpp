#include <set>

#include "check.h"
#include "core/fools.h"
#include "core/pixelart.h"  // bgra

using namespace javil;

namespace {

constexpr int kStripW = kFoolsStrip.r - kFoolsStrip.l, kStripH = kFoolsStrip.b - kFoolsStrip.t;

// How many of `n` clicks, `gap` ms apart, were a last one.
int hits(FoolsClicks& c, int n, uint64_t from, uint64_t gap) {
  int got = 0;
  for (int i = 0; i < n; ++i) got += c.click(from + uint64_t(i) * gap);
  return got;
}

std::vector<uint8_t> map_of(int w, int h, uint8_t both) {
  std::vector<uint8_t> b{'J', 'T', 'M', '1', uint8_t(w & 255), uint8_t(w >> 8), uint8_t(h & 255), uint8_t(h >> 8)};
  b.resize(8 + size_t(w * h + 1) / 2, both);
  return b;
}

}  // namespace

TEST(fools_take_nine_clicks) {
  FoolsClicks c;
  CHECK(hits(c, 8, 1000, 150) == 0);
  CHECK(c.click(1000 + 8 * 150));
}

TEST(fools_count_again_after_the_ninth) {
  FoolsClicks c;
  CHECK(hits(c, 9, 1000, 150) == 1);
  CHECK(hits(c, 8, 1000 + 9 * 150, 150) == 0);
  CHECK(c.click(1000 + 17 * 150));
}

TEST(fools_clicks_may_be_slow_but_not_scattered) {
  FoolsClicks slow;
  CHECK(hits(slow, 9, 5000, kFoolsPauseMs) == 1);
  FoolsClicks scattered;
  CHECK(hits(scattered, 40, 5000, kFoolsPauseMs + 1) == 0);
  FoolsClicks late;  // the click after the pause is the first of a new run
  CHECK(hits(late, 8, 5000, 100) == 0);
  CHECK(hits(late, 8, 20000, 100) == 0);
  CHECK(late.click(20800));
}

TEST(fools_picture_is_centred_and_leaves_room_to_click_beside_it) {
  for (float s : {1.0f, 1.25f, 1.5f, 2.0f, 3.0f}) {
    const int w = int(804 * s), h = int(676 * s);
    const FoolsPlace p = fools_place(w, h, s);
    CHECK(p.scale == s);
    CHECK(p.at.w() == int(kFoolsW * s + 0.5f) && p.at.h() == int(kFoolsH * s + 0.5f));
    CHECK(p.at.l >= int(40 * s) && p.at.t >= int(40 * s));
    CHECK(std::abs(p.at.l - (w - p.at.r)) <= 1 && std::abs(p.at.t - (h - p.at.b)) <= 1);
  }
}

TEST(fools_picture_shrinks_into_a_low_window) {
  const FoolsPlace p = fools_place(1608, 900, 2.0f);
  CHECK(p.scale < 2.0f && p.scale > 1.0f);
  CHECK(p.at.t > 0 && p.at.b < 900 && p.at.l > 0 && p.at.r < 1608);
  CHECK(fools_place(0, 0, 1.0f).at.w() == 0);
}

TEST(fools_picture_takes_its_own_colours_and_no_other_map) {
  const auto good = map_of(kFoolsW, kFoolsH, 0x25), other = map_of(40, 40, 0x25), odd = map_of(kFoolsW, kFoolsH, 0xFF);
  const auto px = fools_picture(*parse_tone_map(good.data(), good.size()));
  CHECK(px.size() == size_t(kFoolsW) * size_t(kFoolsH));
  CHECK(px[0] == bgra({202, 116, 78}) && px[1] == bgra({38, 34, 30}));
  CHECK(fools_picture(*parse_tone_map(other.data(), other.size())).empty());
  for (uint32_t c : fools_picture(*parse_tone_map(odd.data(), odd.size()))) CHECK((c >> 24) == 255);
}

TEST(fools_strip_is_letters_on_yellow_from_edge_to_edge) {
  const auto px = fools_strip(0);
  CHECK(px.size() == size_t(kStripW) * size_t(kStripH));
  CHECK((std::set<uint32_t>(px.begin(), px.end()) == std::set<uint32_t>{bgra({199, 180, 116}), bgra({38, 34, 30})}));
  int longest = 0, run = 0;  // no gap wider than one between letters
  for (int x = 0; x < kStripW; ++x) {
    bool ink = false;
    for (int y = 0; y < kStripH; ++y) ink |= px[size_t(y * kStripW + x)] == bgra({38, 34, 30});
    run = ink ? 0 : run + 1;
    longest = std::max(longest, run);
  }
  CHECK(longest >= 1 && longest <= 5);
}

TEST(fools_strip_runs_left_without_a_jump_for_ever) {
  const auto col = [](const std::vector<uint32_t>& p, int x) {
    std::vector<uint32_t> c;
    for (int y = 0; y < kStripH; ++y) c.push_back(p[size_t(y * kStripW + x)]);
    return c;
  };
  for (uint64_t from : {uint64_t(0), uint64_t(660), uint64_t(86'400'000), uint64_t(1) << 40}) {
    auto was = fools_strip(from);
    int moved = 0;
    for (uint64_t ms = from + 5; ms <= from + 1000; ms += 5) {
      const auto now = fools_strip(ms);
      if (now == was) continue;
      ++moved;
      bool one_left = true;
      for (int x = 0; x + 1 < kStripW; ++x) one_left &= col(now, x) == col(was, x + 1);
      CHECK(one_left);
      was = now;
    }
    CHECK(moved >= 50 && moved <= 70);
  }
}
