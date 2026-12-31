#include <cstdint>
#include <vector>

#include "check.h"
#include "core/backdrop.h"

using namespace javil;

namespace {

// A w x h map where every tone is `tone`.
std::vector<uint8_t> flat_map(int w, int h, int tone) {
  std::vector<uint8_t> b{'J', 'T', 'M', '1', uint8_t(w), uint8_t(w >> 8), uint8_t(h), uint8_t(h >> 8)};
  b.resize(8 + (size_t(w) * size_t(h) + 1) / 2, uint8_t(tone << 4 | tone));
  return b;
}

int inked(const std::vector<uint8_t>& cells) {
  int n = 0;
  for (uint8_t c : cells) n += c ? 1 : 0;
  return n;
}

}  // namespace

TEST(backdrop_parse_tone_map) {
  const auto b = flat_map(3, 2, 7);
  const auto t = parse_tone_map(b.data(), b.size());
  CHECK(t.has_value());
  CHECK_EQ(t->w, 3);
  CHECK_EQ(t->h, 2);
  CHECK_EQ(t->tone(0, 0), 7);
  CHECK_EQ(t->tone(2, 1), 7);
  CHECK_EQ(t->tone(-5, 99), 7);  // clamped into the map
}

TEST(backdrop_parse_rejects_bad_data) {
  auto b = flat_map(4, 4, 1);
  CHECK(!parse_tone_map(b.data(), b.size() - 1).has_value());  // truncated
  CHECK(!parse_tone_map(b.data(), 7).has_value());             // no room for the header
  CHECK(!parse_tone_map(nullptr, 0).has_value());
  b[0] = 'X';
  CHECK(!parse_tone_map(b.data(), b.size()).has_value());  // wrong magic
  auto z = flat_map(0, 4, 1);
  CHECK(!parse_tone_map(z.data(), z.size()).has_value());  // zero width
}

TEST(backdrop_tone_nibbles) {
  // 3 x 1: tones 1, 2, 3 packed as 0x12, 0x30.
  const std::vector<uint8_t> b{'J', 'T', 'M', '1', 3, 0, 1, 0, 0x12, 0x30};
  const auto t = parse_tone_map(b.data(), b.size());
  CHECK(t.has_value());
  CHECK_EQ(t->tone(0, 0), 1);
  CHECK_EQ(t->tone(1, 0), 2);
  CHECK_EQ(t->tone(2, 0), 3);
}

TEST(backdrop_ink_follows_tone_and_strength) {
  const auto paper = flat_map(8, 8, 0), ink = flat_map(8, 8, 15);
  const ToneMap tp = *parse_tone_map(paper.data(), paper.size());
  const ToneMap ti = *parse_tone_map(ink.data(), ink.size());
  CHECK_EQ(inked(backdrop_cells(tp, 16, 16, 1.0f)), 0);
  CHECK_EQ(inked(backdrop_cells(ti, 16, 16, 1.0f)), 256);
  CHECK_EQ(inked(backdrop_cells(ti, 16, 16, 0.5f)), 128);  // half the Bayer thresholds
  CHECK_EQ(inked(backdrop_cells(ti, 16, 16, 0.0f)), 0);
}

TEST(backdrop_covers_the_grid) {
  // Left half paper, right half ink, 4 x 2. A grid twice as wide keeps the halves; a tall grid crops the sides.
  const std::vector<uint8_t> b{'J', 'T', 'M', '1', 4, 0, 2, 0, 0x00, 0xFF, 0x00, 0xFF};
  const ToneMap t = *parse_tone_map(b.data(), b.size());
  const auto wide = backdrop_cells(t, 8, 4, 1.0f);
  CHECK_EQ(wide.size(), size_t(32));
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 8; ++x) CHECK_EQ(int(wide[size_t(y * 8 + x)]), x >= 4 ? 1 : 0);
  const auto tall = backdrop_cells(t, 2, 4, 1.0f);  // scale 2: the middle 1 x 2 columns of the art, one each side
  for (int y = 0; y < 4; ++y) {
    CHECK_EQ(int(tall[size_t(y * 2)]), 0);
    CHECK_EQ(int(tall[size_t(y * 2 + 1)]), 1);
  }
  CHECK(backdrop_cells(t, 0, 4, 1.0f).empty());
}

TEST(art_cells_follow_tone_and_ground) {
  const auto paper = flat_map(8, 8, 0), ink = flat_map(8, 8, 15);
  const ToneMap tp = *parse_tone_map(paper.data(), paper.size());
  const ToneMap ti = *parse_tone_map(ink.data(), ink.size());
  // Of the 16 thresholds, 14 are under 0.9 and 14 are under 0.85.
  CHECK_EQ(inked(art_cells(ti, 0, 0, 16, 16, true)), 14 * 16);
  CHECK_EQ(inked(art_cells(tp, 0, 0, 16, 16, true)), 0);
  CHECK_EQ(inked(art_cells(ti, 0, 0, 16, 16, false)), 0);
  CHECK_EQ(inked(art_cells(tp, 0, 0, 16, 16, false)), 14 * 16);
}
TEST(art_cells_share_one_picture) {
  std::vector<uint8_t> b = flat_map(60, 340, 0);
  for (size_t i = 8; i < b.size(); ++i) b[i] = uint8_t(i * 37);
  const ToneMap t = *parse_tone_map(b.data(), b.size());
  const auto all = art_cells(t, 0, 0, 60, 80, true);
  const auto part = art_cells(t, 21, 54, 30, 20, true);
  CHECK_EQ(part.size(), size_t(600));
  for (int y = 0; y < 20; ++y)
    for (int x = 0; x < 30; ++x) CHECK_EQ(int(part[size_t(y * 30 + x)]), int(all[size_t((y + 54) * 60 + x + 21)]));
}
TEST(art_cells_start_at_the_art_origin) {
  // One solid pixel at the map pixel under the window's inner top-left: it fills cells (0..1, 0..1) and no others.
  std::vector<uint8_t> b = flat_map(60, 340, 0);
  const size_t i = size_t(kArtMapY) * 60 + size_t(kArtMapX);
  b[8 + i / 2] = i % 2 ? 0x0F : 0xF0;
  const auto cells = art_cells(*parse_tone_map(b.data(), b.size()), 0, 0, 4, 4, true);
  CHECK_EQ(inked(cells), 4);
  CHECK(cells[0] && cells[1] && cells[4] && cells[5]);
}
TEST(art_cells_clamp_past_the_map) {
  const auto ink = flat_map(4, 4, 15);
  const ToneMap t = *parse_tone_map(ink.data(), ink.size());
  CHECK_EQ(inked(art_cells(t, 5000, 5000, 16, 16, true)), 14 * 16);
  CHECK(art_cells(t, 0, 0, 0, 5, true).empty());
}
