#include "check.h"
#include "core/resolution.h"

using namespace javil;

TEST(output_size_rules) {
  CHECK(output_size({2560, 1600}, ResolutionCap::P1080) == Size{1728, 1080});
  CHECK(output_size({600, 400}, ResolutionCap::P1080) == Size{600, 400});    // never upscale
  CHECK(output_size({601, 401}, ResolutionCap::Original) == Size{600, 400});  // even
  CHECK(output_size({7680, 2160}, ResolutionCap::P480) == Size{1706, 480});
}
TEST(bitrate_rules) {
  CHECK_EQ(bitrate_for({1920, 1080}, 60), 14929920u);
  CHECK_EQ(bitrate_for({320, 240}, 24), 4000000u);
  CHECK_EQ(bitrate_for({7680, 4320}, 120), 60000000u);
}
TEST(step_down_ladder) {
  Size src{7680, 2160};
  auto a = next_step_down(src, {{7680, 2160}, 120});
  CHECK(a && a->out == Size{5120, 1440} && a->fps == 120);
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
