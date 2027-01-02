#include <cmath>
#include <cstdlib>

#include "check.h"
#include "core/bar_zoom.h"

using namespace javil;

namespace {
constexpr int64_t kMinute = 60'000, kHour = 60 * kMinute;
constexpr BarRange whole(int64_t length) { return {0, length}; }
}  // namespace

TEST(bar_zooms_over_ten_minutes) {
  CHECK(!bar_zooms(10 * kMinute) && bar_zooms(10 * kMinute + 1000));
  CHECK(zoom_bar(whole(10 * kMinute), 10 * kMinute, 0.5, 5) == whole(10 * kMinute));
  CHECK(zoom_bar({}, 0, 0.5, 1) == BarRange{});
}

TEST(bar_zoom_keeps_what_is_under_the_pointer) {
  for (const int64_t length : {11 * kMinute, kHour, 4 * kHour})
    for (const double at : {0.0, 0.1, 0.37, 0.5, 0.99, 1.0}) {
      BarRange r = whole(length);
      const int64_t under = bar_ms(r, at);
      for (int i = 0; i < 30; ++i) {
        const BarRange was = r;
        r = zoom_bar(r, length, at, 1);
        CHECK(std::llabs(bar_ms(r, at) - under) <= 1);
        CHECK(r.from >= 0 && r.to <= length && r.to - r.from >= 30'000);
        if (r.to - r.from > 30'000) CHECK(std::fabs(double(was.to - was.from) / double(r.to - r.from) - 1.5) < 0.001);
      }
      CHECK_EQ(r.to - r.from, int64_t(30'000));
      CHECK(zoom_bar(r, length, 0.8, -30) == whole(length));  // out again, wherever the pointer is
      CHECK(zoom_bar(r, length, 0.8, 0) == r);
    }
  CHECK(zoom_bar({0, 30'000}, kHour, 1, -1) == (BarRange{0, 45'000}));  // never before the start
  CHECK(zoom_bar({kHour - 30'000, kHour}, kHour, 0, -1) == (BarRange{kHour - 45'000, kHour}));
}

TEST(bar_follows_what_plays) {
  const BarRange r{60'000, 90'000};
  CHECK(follow_bar(r, kHour, 60'000) == r && follow_bar(r, kHour, 89'999) == r);
  CHECK(follow_bar(r, kHour, 90'000) == (BarRange{90'000, 120'000}));
  CHECK(follow_bar(r, kHour, 200'000) == (BarRange{180'000, 210'000}));
  CHECK(follow_bar(r, kHour, 59'000) == (BarRange{30'000, 60'000}));
  CHECK(follow_bar(r, kHour, 0) == (BarRange{0, 30'000}));
  CHECK(follow_bar(r, kHour, kHour) == (BarRange{kHour - 30'000, kHour}));
  CHECK(follow_bar({kHour - 30'000, kHour}, kHour, kHour) == (BarRange{kHour - 30'000, kHour}));
  CHECK(follow_bar(whole(kHour), kHour, kHour) == whole(kHour));
  CHECK(follow_bar({}, 0, 5) == BarRange{});
}

TEST(bar_slides_by_its_middle) {
  const BarRange r{0, 30'000};
  CHECK(slide_bar(r, kHour, 0.5) == (BarRange{kHour / 2 - 15'000, kHour / 2 + 15'000}));
  CHECK(slide_bar(r, kHour, 0) == r && slide_bar(r, kHour, -3) == r);
  CHECK(slide_bar(r, kHour, 1) == (BarRange{kHour - 30'000, kHour}));
  CHECK(slide_bar(whole(kHour), kHour, 0.1) == whole(kHour));
}

TEST(bar_shares) {
  const BarRange r{60'000, 90'000};
  CHECK_EQ(bar_share(r, 60'000), 0.0f);
  CHECK_EQ(bar_share(r, 90'000), 1.0f);
  CHECK(bar_share(r, 59'999) < 0 && bar_share(r, 90'001) > 1);
  CHECK_EQ(bar_ms(r, 0.5), int64_t(75'000));
  CHECK_EQ(bar_share({}, 5), 0.0f);
}
