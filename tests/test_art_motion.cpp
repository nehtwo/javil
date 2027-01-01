#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "check.h"
#include "core/art_motion.h"
#include "core/backdrop.h"

using namespace javil;

namespace {

constexpr RectI kBox = ArtMotion::kBox;

// A map the size of the artwork, every tone from a rule: stripes that rise and fall.
std::vector<uint8_t> striped_map() {
  std::vector<uint8_t> b{'J', 'T', 'M', '1', uint8_t(905 & 255), uint8_t(905 >> 8), uint8_t(1280 & 255), uint8_t(1280 >> 8)};
  const auto tone = [](int i) {
    const int a = (i % 905 * 2 + i / 905 * 3) % 60;
    return uint8_t(std::min(a, 60 - a) / 2);
  };
  for (int i = 0; i < 905 * 1280; i += 2) b.push_back(uint8_t(tone(i) << 4 | tone(i + 1)));
  return b;
}

struct Made {
  std::vector<uint8_t> bytes = striped_map();
  ToneMap map = *parse_tone_map(bytes.data(), bytes.size());
  ArtMotion art{map};
};

}  // namespace

TEST(art_motion_starts_as_the_still_picture) {
  Made m;
  m.art.at(0);
  int off = 0;
  for (int y = kBox.t - 3; y < kBox.b + 3; ++y)
    for (int x = kBox.l - 3; x < kBox.r + 3; ++x) off += m.art.tone(x, y) != float(m.map.tone(x, y)) / 15.0f;
  CHECK_EQ(off, 0);
  m.art.at(0.01);  // and it does not jump as it begins
  float most = 0;
  for (int y = kBox.t; y < kBox.b; ++y)
    for (int x = kBox.l; x < kBox.r; ++x) most = std::max(most, std::fabs(m.art.tone(x, y) - float(m.map.tone(x, y)) / 15.0f));
  CHECK(most < 0.03f);
}

TEST(art_motion_moves_as_designed) {
  struct Pin {
    double at;
    int x, y;
    float tone;
  };
  constexpr Pin kPins[] = {
    {2, 300, 860, 0.0106f}, {2, 262, 750, 0.5517f},
    {2, 330, 940, 0.0000f}, {2, 380, 800, 0.6883f},
    {2, 360, 750, 1.0000f}, {2, 300, 680, 0.0487f},
    {2, 430, 740, 0.5777f}, {2, 460, 800, 0.6133f},
    {2, 550, 938, 0.2613f}, {2, 575, 740, 0.8942f},
    {2, 660, 750, 0.6106f}, {2, 630, 830, 1.0000f},
    {2, 640, 930, 0.5413f}, {2, 300, 590, 0.8566f},
    {2, 340, 700, 0.6335f}, {2, 420, 690, 0.4000f},
    {2, 690, 768, 0.4547f}, {2, 570, 790, 0.6207f},
    {2, 520, 980, 0.6667f}, {2, 244, 700, 0.2667f},
    {2, 700, 980, 0.6667f}, {2, 645, 870, 0.0000f},
    {7.3, 300, 860, 0.0553f}, {7.3, 262, 750, 0.5537f},
    {7.3, 330, 940, 0.0204f}, {7.3, 380, 800, 0.6955f},
    {7.3, 360, 750, 1.0000f}, {7.3, 300, 680, 0.0090f},
    {7.3, 430, 740, 0.7888f}, {7.3, 460, 800, 0.6391f},
    {7.3, 550, 938, 0.4336f}, {7.3, 575, 740, 0.0940f},
    {7.3, 660, 750, 1.0000f}, {7.3, 630, 830, 1.0000f},
    {7.3, 640, 930, 0.3013f}, {7.3, 300, 590, 0.8944f},
    {7.3, 340, 700, 0.6305f}, {7.3, 420, 690, 0.8100f},
    {7.3, 690, 768, 0.4791f}, {7.3, 570, 790, 0.7597f},
    {7.3, 520, 980, 0.6667f}, {7.3, 244, 700, 0.2667f},
    {7.3, 700, 980, 0.6667f}, {7.3, 645, 870, 0.0000f},
  };
  Made m;
  for (const Pin& p : kPins) {
    m.art.at(p.at);
    const float got = m.art.tone(p.x, p.y);
    CHECK(std::fabs(got - p.tone) < 0.004f);
    if (std::fabs(got - p.tone) >= 0.004f) std::printf("     at %.1f, %d %d: %.4f, not %.4f\n", p.at, p.x, p.y, got, p.tone);
  }
}

TEST(art_motion_keeps_to_its_box) {
  Made m;
  m.art.at(3.3);
  int off = 0;
  for (int y = 0; y < 1280; ++y)
    for (int x = 0; x < 905; ++x) {
      const bool in = x >= kBox.l && x < kBox.r && y >= kBox.t && y < kBox.b;
      const bool edge = in && (x < kBox.l + 2 || x >= kBox.r - 1 || y < kBox.t + 2 || y >= kBox.b - 2);  // no cut at its border
      if (!in || edge) off += m.art.tone(x, y) != float(m.map.tone(x, y)) / 15.0f;
    }
  CHECK_EQ(off, 0);
}

TEST(art_motion_another_picture_stands_still) {
  const std::vector<uint8_t> b{'J', 'T', 'M', '1', 2, 0, 1, 0, 0x1F};
  ArtMotion a(*parse_tone_map(b.data(), b.size()));
  a.at(4);
  CHECK_EQ(a.tone(0, 0), 1.0f / 15.0f);
  CHECK_EQ(a.tone(1, 0), 1.0f);
}

TEST(art_cells_follow_the_movement) {
  Made m;
  for (bool light : {false, true}) {
    const auto still = art_cells(m.map, 21, 54, 760, 400, light);
    auto cells = still;
    m.art.at(0);
    move_art_cells(cells, m.art, 21, 54, 760, 400, light);
    CHECK(cells == still);
    m.art.at(5);
    move_art_cells(cells, m.art, 21, 54, 760, 400, light);
    CHECK(cells != still);
    m.art.at(0);
    move_art_cells(cells, m.art, 21, 54, 760, 400, light);
    CHECK(cells == still);  // nothing of it stays behind
  }
  for (const Size z : {Size{645, 915}, Size{430, 610}, Size{300, 700}, Size{1290, 1830}}) {
    const auto still = backdrop_cells(m.map, z.w, z.h, 1.0f);
    auto cells = still;
    m.art.at(0);
    move_backdrop_cells(cells, m.art, z.w, z.h, 1.0f);
    CHECK(cells == still);
    m.art.at(5);
    move_backdrop_cells(cells, m.art, z.w, z.h, 1.0f);
    CHECK(cells != still);
    m.art.at(0);
    move_backdrop_cells(cells, m.art, z.w, z.h, 1.0f);
    CHECK(cells == still);
  }
}
