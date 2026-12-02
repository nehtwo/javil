#include <numeric>

#include "check.h"
#include "core/gif_logic.h"

using namespace javil;

TEST(gif_quality_rates_and_sizes) {
  CHECK_EQ(gif_fps(GifQuality::Low), 10);
  CHECK_EQ(gif_fps(GifQuality::High), 15);
  CHECK(gif_size({1920, 1080}, GifQuality::High) == (Size{1280, 720}));
  CHECK(gif_size({1920, 1080}, GifQuality::Low) == (Size{640, 360}));
  CHECK(gif_size({600, 900}, GifQuality::Low) == (Size{427, 640}));  // portrait: the height is the long side
  CHECK(gif_size({500, 300}, GifQuality::High) == (Size{500, 300}));  // never made bigger
  CHECK(gif_size({5000, 3}, GifQuality::Low) == (Size{640, 1}));     // never 0
}

TEST(gif_export_frames_drop_for_low) {
  // 15 fps source, 30 frames (2 s): HIGH keeps every frame, LOW shows 20 frames.
  const auto high = export_frames(0, 29, 15, 15);
  CHECK_EQ(high.size(), size_t(30));
  CHECK_EQ(high.front(), 0);
  CHECK_EQ(high.back(), 29);
  const auto low = export_frames(0, 29, 15, 10);
  CHECK_EQ(low.size(), size_t(20));
  CHECK_EQ(low[0], 0);
  CHECK_EQ(low[1], 1);  // 0.1 s -> frame 1.5, the one on screen is 1
  CHECK_EQ(low[2], 3);
  CHECK(low.back() <= 29);
  const auto trimmed = export_frames(10, 12, 15, 15);
  CHECK(trimmed == (std::vector<int>{10, 11, 12}));
  CHECK(export_frames(5, 5, 15, 10) == std::vector<int>{5});  // one frame still exports
}

TEST(gif_delays_add_up) {
  const auto d = frame_delays_cs(15, 15);
  CHECK_EQ(std::accumulate(d.begin(), d.end(), 0), 100);
  for (int v : d) CHECK(v == 6 || v == 7);
  const auto l = frame_delays_cs(10, 10);
  CHECK(l == std::vector<int>(10, 10));
}

TEST(gif_merge_runs_of_identical_frames) {
  const std::vector<int> frames{0, 1, 2, 3, 4};
  const std::vector<int> delays{7, 6, 7, 7, 6};
  // Frames 1 and 2 equal frame 0; frame 4 equals 3.
  auto same = [](int a, int b) { return (a <= 2 && b <= 2) || (a >= 3 && b >= 3); };
  const auto runs = merge_runs(frames, delays, same);
  CHECK(runs == (std::vector<GifRun>{{0, 20}, {3, 13}}));
  CHECK(merge_runs({}, {}, same).empty());
}

TEST(gif_times_and_trim) {
  CHECK_EQ(frame_at_ms(0), 0);
  CHECK_EQ(frame_at_ms(1000), 15);
  CHECK_EQ(frame_time_ms(15), int64_t(1000));
  CHECK(gif_time(4200) == L"0:04.2");
  CHECK(gif_time(65000) == L"1:05.0");
  int a = -3, b = 99;
  clamp_trim(30, a, b);
  CHECK_EQ(a, 0);
  CHECK_EQ(b, 29);
  a = 20, b = 10;
  clamp_trim(30, a, b);
  CHECK(a <= b);
}

TEST(gif_scale_averages) {
  // 4 x 2 -> 2 x 1: each output pixel averages a 2 x 2 block.
  const uint32_t src[8] = {0xFF000000u, 0xFFFFFFFFu, 0xFF102030u, 0xFF102030u,
                           0xFF000000u, 0xFFFFFFFFu, 0xFF102030u, 0xFF102030u};
  uint32_t dst[2] = {};
  scale_bgra(src, {4, 2}, 4, dst, {2, 1});
  CHECK_EQ(dst[0], 0xFF808080u);
  CHECK_EQ(dst[1], 0xFF102030u);
  uint32_t same[8] = {};
  scale_bgra(src, {4, 2}, 4, same, {4, 2});  // same size: a copy
  CHECK_EQ(same[2], 0xFF102030u);
}
