#include <numeric>
#include <vector>

#include "check.h"
#include "core/picture_times.h"

using javil::PictureTimes;
using V = std::vector<uint32_t>;

static void wrote(PictureTimes& t, std::initializer_list<int64_t> ticks) {
  for (int64_t k : ticks) t.wrote(k);
}

TEST(picture_times_every_tick) {
  PictureTimes t;
  t.start(30);
  wrote(t, {0, 1, 2, 3, 4});
  CHECK(t.durations(4, 30000) == V{1000, 1000, 1000, 1000});
}
TEST(picture_times_gap_inside) {
  PictureTimes t;
  t.start(30);
  wrote(t, {0, 1, 5, 6});
  CHECK(t.durations(3, 30000) == V{1000, 4000, 1000});
}
TEST(picture_times_gap_between) {
  PictureTimes t;
  t.start(30);
  wrote(t, {0, 1, 2});  // the third one's end is not known yet, so it gets one tick
  CHECK(t.durations(3, 30000) == V{1000, 1000, 1000});
  wrote(t, {10, 11, 12});  // the time that was lost goes on the next picture
  CHECK(t.durations(2, 30000) == V{8000, 1000});
}
TEST(picture_times_first_tick_late) {
  PictureTimes t;
  t.start(30);
  wrote(t, {2, 3, 4});
  CHECK(t.durations(2, 30000) == V{3000, 1000});
}
TEST(picture_times_no_rounding_drift) {
  PictureTimes t;
  t.start(144);
  for (int64_t k = 0; k <= 14400; ++k) t.wrote(k);
  uint64_t sum = 0;
  for (size_t left = 14400; left > 0;) {
    const size_t n = left < 43 ? left : 43;
    for (uint32_t d : t.durations(n, 30000)) sum += d;
    left -= n;
  }
  CHECK_EQ(sum, uint64_t(3000000));
}
TEST(picture_times_agree) {
  PictureTimes t;
  t.start(144);  // 208.33 units: the sink's own lengths are a unit off now and then
  wrote(t, {0, 1, 5, 6, 7});
  CHECK(t.agrees({209, 833, 208}, 30000));
  CHECK(t.durations(3, 30000) == V{208, 834, 208});  // asking changed nothing
  CHECK(t.agrees({208, 90000}, 30000));  // the last one's length is not the sink's to know
}
TEST(picture_times_disagree) {
  PictureTimes t;
  t.start(30);
  wrote(t, {0, 1, 5, 6, 7});
  CHECK(!t.agrees({1000, 1000, 1000}, 30000));  // it should be {1000, 4000, 1000}
  CHECK(!t.agrees({1000, 4000, 1000}, 30000));  // and it stays that way
  t.start(30);
  wrote(t, {0, 1, 2});
  CHECK(t.agrees({1000, 1000}, 30000));  // until the encoder opens again
}
TEST(picture_times_more_than_written) {
  PictureTimes t;
  t.start(30);
  wrote(t, {0, 1});
  CHECK(!t.agrees({1000, 1000, 1000}, 30000));
}
TEST(picture_times_runs_dry) {
  PictureTimes t;
  t.start(30);
  wrote(t, {0});
  CHECK(t.durations(3, 30000) == V{1000, 1000, 1000});
}
