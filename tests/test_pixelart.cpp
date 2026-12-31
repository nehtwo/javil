#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

#include "check.h"
#include "core/pixelart.h"

using namespace javil;

TEST(glyphs_shape) {
  for (char c : std::string("javil")) {
    auto g = glyph5x7(c);
    CHECK(g);
    if (!g) continue;
    for (auto r : *g) CHECK_EQ(strlen(r), 5u);
  }
  CHECK(glyph5x7('z') == nullptr);
  CHECK_EQ(pixel_text_width("javil", 1), 29);
  CHECK_EQ(pixel_text_width("javil", 3), 87);
}
TEST(logo_art_shape) {
  for (int y = 0; y < 64; ++y) {
    CHECK_EQ(strlen(kLogo64[y]), 64u);
    CHECK_EQ(strlen(kLogo64Rec[y]), 64u);
    CHECK(strspn(kLogo64[y], ".BDHX") == 64);
    CHECK(strspn(kLogo64Rec[y], ".BDHX") == 64);
  }
  for (int y = 0; y < 32; ++y) {
    CHECK_EQ(strlen(kLogo32[y]), 32u);
    CHECK_EQ(strlen(kLogo32Rec[y]), 32u);
    CHECK(strspn(kLogo32[y], ".BDHX") == 32);
    CHECK(strspn(kLogo32Rec[y], ".BDHX") == 32);
  }
  for (int y = 0; y < 16; ++y) {
    CHECK_EQ(strlen(kLogo16[y]), 16u);
    CHECK_EQ(strlen(kLogo16Rec[y]), 16u);
    CHECK(strspn(kLogo16[y], ".BDHX") == 16);
    CHECK(strspn(kLogo16Rec[y], ".BDHX") == 16);
  }
}
TEST(icon_pixels_palette_only) {
  for (int size : {16, 20, 24, 32, 48, 64, 128, 256})
    for (bool rec : {false, true}) {
      auto px = render_icon_pixels(size, ThemeId::Terminal, rec);
      auto p = palette_for(ThemeId::Terminal);
      CHECK_EQ(px.size(), size_t(size * size));
      bool any = false;
      for (uint32_t v : px) {
        CHECK(v == 0 || v == bgra(p.base) || v == bgra(p.dither) || v == bgra(p.highlight));
        any |= v != 0;
      }
      CHECK(any);
    }
  auto px = render_icon_pixels(24, ThemeId::Monochrome, false);
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 24; ++x)
      if (x < 4 || x >= 20 || y < 4 || y >= 20) CHECK_EQ(px[y * 24 + x], 0u);
}
TEST(icon_recording_differs) {
  CHECK(render_icon_pixels(32, ThemeId::Terminal, false) != render_icon_pixels(32, ThemeId::Terminal, true));
  CHECK(render_icon_pixels(16, ThemeId::Terminal, false) != render_icon_pixels(16, ThemeId::Terminal, true));
  CHECK(render_icon_pixels(64, ThemeId::Terminal, false) != render_icon_pixels(64, ThemeId::Terminal, true));
}

TEST(icon_256_is_the_64_art_at_four_times) {
  const auto big = render_icon_pixels(256, ThemeId::Monochrome, false);
  const auto p = palette_for(ThemeId::Monochrome);
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x) {
      const char c = kLogo64[y][x];
      const uint32_t want = c == 'B' ? bgra(p.base) : c == 'H' ? bgra(p.highlight) : c == 'D' ? bgra(p.dither) : 0u;
      if (c == 'X') continue;
      for (int d = 0; d < 4; ++d) CHECK_EQ(big[size_t(y * 4 + d) * 256 + size_t(x * 4 + d)], want);
    }
}

TEST(arch_is_a_pointed_window) {
  auto width = [](int y) {
    int n = 0;
    for (int x = 0; x < kArchW; ++x) {
      const Arch a = arch_at(x, y);
      n += a == Arch::Edge || a == Arch::Glass;
    }
    return n;
  };
  CHECK_EQ(width(0), 1);  // comes to a point
  for (int y = 1; y < kArchH; ++y) CHECK(width(y) >= width(y - 1) && width(y) <= width(y - 1) + 2);
  CHECK_EQ(width(kArchH - 1), kArchW);  // stands on its full width
  for (int y = -3; y < kArchH + 3; ++y)
    for (int x = -3; x < kArchW + 3; ++x) CHECK(arch_at(x, y) == arch_at(kArchW - 1 - x, y));
  CHECK(arch_at(8, 12) == Arch::Glass);
  CHECK(arch_at(0, 20) == Arch::Edge);
  CHECK(arch_at(8, kArchH - 1) == Arch::Edge);
}
TEST(arch_ring_leaves_a_gap) {
  CHECK(arch_at(-1, 20) == Arch::None);
  CHECK(arch_at(-2, 20) == Arch::Ring);
  CHECK(arch_at(-3, 20) == Arch::Ring);
  CHECK(arch_at(-4, 20) == Arch::None);
  CHECK(arch_at(8, -1) == Arch::None);
  CHECK(arch_at(8, -3) == Arch::Ring);
  CHECK(arch_at(0, 0) == Arch::None);  // the ring follows the arch, not its box
}
TEST(arch_glass_darkens_to_the_bottom_right) {
  int left = 0, right = 0;
  for (int y = 12; y < kArchH - 1; ++y)
    for (int x = 1; x < 8; ++x) {
      left += arch_glass_dark(x, y);
      right += arch_glass_dark(x + 8, y);
    }
  CHECK(left < right);
  CHECK(!arch_glass_dark(8, 2));
  CHECK(arch_glass_dark(15, 22));
  CHECK(arch_glass_dark(4, 16) == arch_glass_dark(5, 17));  // 2 x 2 cells
}

TEST(trim_is_a_band_with_marks_all_round) {
  for (const auto& [w, h] : {std::pair{766, 358}, {75, 48}}) {
    int marks = 0, inside = 0;
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const Trim t = trim_at(x, y, w, h);
        CHECK(t == trim_at(w - 1 - x, y, w, h) && t == trim_at(x, h - 1 - y, w, h));
        const int edge = std::min({x, y, w - 1 - x, h - 1 - y});
        const bool corner = std::min(x, w - 1 - x) < kTrimCorner && std::min(y, h - 1 - y) < kTrimCorner;
        CHECK((t == Trim::None) == (edge >= kTrim && !corner));
        if (edge == 0 && !corner) CHECK(t == Trim::Band);
        if (edge == kTrim - 1 && !corner) CHECK(t == Trim::Line);  // all along the inside
        marks += t == Trim::Mark;
        inside += t == Trim::None;
      }
    CHECK(marks > 0 && inside > 0);
  }
  // The Settings window's: whole lozenges all along, the middle one of the long sides 1 px wider.
  auto row = [](int x) { return trim_at(x, 3, 766, 358) == Trim::Mark; };
  int lozenges = 0;
  for (int x = kTrimCorner; x < 766 - kTrimCorner; ++x) lozenges += row(x) && row(x + 1) && !row(x + 2) && !row(x - 1);
  CHECK_EQ(lozenges, 2 * 93);  // each is pierced: two marks either side of its hole
  CHECK(trim_at(-1, 5, 100, 100) == Trim::None);
  CHECK(trim_at(5, 100, 100, 100) == Trim::None);
}

TEST(maltese_cross_has_eight_points) {
  auto on = [](int x, int y) { return cross_at(x, y) == Cross::Edge || cross_at(x, y) == Cross::Fill; };
  const int n = kCross, mid = n / 2;
  CHECK_EQ(n % 2, 1);
  for (int y = -3; y < n + 3; ++y)
    for (int x = -3; x < n + 3; ++x) {
      CHECK(cross_at(x, y) == cross_at(n - 1 - x, y));  // the same in all four directions
      CHECK(cross_at(x, y) == cross_at(y, x));
      if (x < 0 || y < 0 || x >= n || y >= n) CHECK(!on(x, y));
    }
  int runs = 0;  // each arm ends in two points: two separate runs along the top row
  for (int x = 0; x < n; ++x) runs += on(x, 0) && !on(x - 1, 0);
  CHECK_EQ(runs, 2);
  CHECK(!on(mid, 0) && !on(mid, 3));  // with a notch between them
  CHECK(on(mid, mid) && on(mid, mid / 2 + 1));
  CHECK(!on(0, 0) && !on(4, 4));  // nothing on the diagonals
  int fill = 0;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) fill += cross_at(x, y) == Cross::Fill;
  CHECK(fill > 60);                               // room inside for the hovered look
  CHECK(cross_at(mid, 2) == Cross::Halo || cross_at(mid, 2) == Cross::None);
  CHECK(cross_at(-1, mid - 7) == Cross::Halo);    // ground round it, 2 px
  CHECK(cross_at(-3, mid - 7) == Cross::None);
}
