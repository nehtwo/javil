#include "check.h"
#include "core/resolution.h"

using namespace javil;

TEST(output_size_rules) {
  CHECK(output_size({2560, 1600}, ResolutionCap::P1080) == Size{1728, 1080});
  CHECK(output_size({600, 400}, ResolutionCap::P1080) == Size{600, 400});    // never upscale
  CHECK(output_size({601, 401}, ResolutionCap::Original) == Size{600, 400});  // even
  CHECK(output_size({7680, 2160}, ResolutionCap::P480) == Size{1706, 480});
}
TEST(step_down_keeps_bitrate) {
  const Size src{3840, 2160};
  auto c = next_step_down(src, {src, 120, 40});
  CHECK(c.has_value());
  CHECK_EQ(c->bitrate_mbps, 40);
  for (int i = 0; c && i < 32; ++i, c = next_step_down(src, *c)) CHECK_EQ(c->bitrate_mbps, 40);
}
TEST(step_down_ladder) {
  Size src{7680, 2160};
  auto a = next_step_down(src, {{7680, 2160}, 120});
  CHECK(a && a->out == Size{4096, 1152} && a->fps == 120);  // the 1440 step, also held to 4096 wide
  auto a2 = next_step_down(src, *a);
  CHECK(a2 && a2->out == Size{3840, 1080} && a2->fps == 120);
  auto b = next_step_down(src, {{1706, 480}, 120});
  CHECK(b && b->out == Size{1706, 480} && b->fps == 60);
  auto c = next_step_down(src, {{1706, 480}, 60});
  CHECK(c && c->fps == 30);
  auto d = next_step_down(src, {{1706, 480}, 30});
  CHECK(d && d->fps == 24);
  CHECK(!next_step_down(src, {{1706, 480}, 24}));
  auto e = next_step_down(src, {{1706, 480}, 144});  // off-ladder fps
  CHECK(e && e->fps == 120);
  auto f = next_step_down(src, {{1706, 480}, 50});
  CHECK(f && f->fps == 30);
}
TEST(fps_choices_rule) {
  CHECK(fps_choices(60) == std::vector<int>{24, 30, 60});
  CHECK(fps_choices(50) == std::vector<int>{24, 30, 60});  // 60 is always offered; only 120 needs >= 120 Hz
  CHECK(fps_choices(119) == std::vector<int>{24, 30, 60});
  CHECK(fps_choices(120) == std::vector<int>{24, 30, 60, 120});
  CHECK(fps_choices(270) == std::vector<int>{24, 30, 60, 120});
}
TEST(fit_rect_letterbox) {
  CHECK(fit_rect({1000, 500}, {800, 800}) == RectI{0, 200, 800, 600});
  CHECK(fit_rect({500, 1000}, {801, 800}) == RectI{200, 0, 600, 800});  // odd pixel goes right
}
TEST(step_down_caps_the_width) {  // a wide strip has no height step left; its width alone must come down
  const Size strip{6000, 400};
  auto a = next_step_down(strip, {strip, 60});
  CHECK(a && a->out == Size{4096, 272} && a->fps == 60);
  CHECK(next_step_down({20000, 300}, {{20000, 300}, 60})->out.w <= kMaxEncodeWidth);
}
TEST(step_down_always_ends_and_reaches_an_encodable_size) {
  for (Size src : {Size{6000, 400}, Size{5000, 300}, Size{20000, 300}, Size{7680, 4320}, Size{16384, 2},
                   Size{1366, 768}, Size{2, 2}}) {
    for (int fps : {120, 60, 24}) {
      int steps = 0;
      bool encodable = false;
      for (std::optional<EncodeChoice> c = EncodeChoice{output_size(src, ResolutionCap::Original), fps}; c;
           c = next_step_down(src, *c)) {
        CHECK(c->out.w >= 2 && c->out.h >= 2 && c->out.w % 2 == 0 && c->out.h % 2 == 0);
        encodable = encodable || (c->out.w <= kMaxEncodeWidth && c->out.h <= 2160);
        CHECK(++steps < 32);
        if (steps >= 32) break;
      }
      CHECK(encodable);
    }
  }
}
TEST(align16_rounds_down_and_stays_even) {
  CHECK(align16_down({1366, 768}) == Size{1360, 768});
  CHECK(align16_down({1002, 562}) == Size{992, 560});
  CHECK(align16_down({1920, 1080}) == Size{1920, 1072});
  CHECK(align16_down({1280, 720}) == Size{1280, 720});  // already aligned
  CHECK(align16_down({10, 30}) == Size{10, 16});         // below 16 a side keeps its own even size
}

TEST(migrated_bitrate_follows_the_old_formula) {
  const Size mon{2560, 1440};
  // standard 0.12, high 0.20, max 0.32 bits per pixel, rounded to 5 Mbps, 5..100
  CHECK_EQ(*migrated_bitrate_mbps(L"max", ResolutionCap::P1440, 120, mon), 100);   // 141 Mbps, clamped
  CHECK_EQ(*migrated_bitrate_mbps(L"standard", ResolutionCap::P1080, 60, mon), 15);  // 14.9
  CHECK_EQ(*migrated_bitrate_mbps(L"high", ResolutionCap::P1080, 60, mon), 25);      // 24.9
  CHECK_EQ(*migrated_bitrate_mbps(L"max", ResolutionCap::P1080, 60, mon), 40);       // 39.8
  CHECK_EQ(*migrated_bitrate_mbps(L"standard", ResolutionCap::P2160, 60, mon), 60);  // 59.7
  CHECK_EQ(*migrated_bitrate_mbps(L"high", ResolutionCap::P2160, 60, mon), 100);     // 99.5
  CHECK_EQ(*migrated_bitrate_mbps(L"standard", ResolutionCap::P1440, 60, mon), 25);  // 26.5
  CHECK_EQ(*migrated_bitrate_mbps(L"standard", ResolutionCap::P720, 30, mon), 5);    // 3.3, floor of the range
  CHECK_EQ(*migrated_bitrate_mbps(L"max", ResolutionCap::P720, 30, mon), 10);        // 8.8
  CHECK_EQ(*migrated_bitrate_mbps(L"high", ResolutionCap::P480, 30, mon), 5);        // 2.5 -> 5
  // Original uses the monitor's size
  CHECK_EQ(*migrated_bitrate_mbps(L"standard", ResolutionCap::Original, 60, {1920, 1080}), 15);
  CHECK_EQ(*migrated_bitrate_mbps(L"standard", ResolutionCap::Original, 60, {0, 0}), 15);  // unknown: 1920 x 1080
  CHECK(!migrated_bitrate_mbps(L"ultra", ResolutionCap::P1080, 60, mon).has_value());
  CHECK(!migrated_bitrate_mbps(L"", ResolutionCap::P1080, 60, mon).has_value());
}
