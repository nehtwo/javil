#pragma once
// The stretch of a long clip that its bar shows. All times are ms from the clip's start.
#include <cstdint>

namespace javil {

struct BarRange {
  int64_t from = 0, to = 0;
  bool operator==(const BarRange&) const = default;
};

inline constexpr int64_t kBarZoomsMs = 10 * 60'000, kBarLeastMs = 30'000;

bool bar_zooms(int64_t length_ms);  // only one over 10 minutes
// One notch shows 1.5 times less (or more, below 0), and what is under `pointer`, 0 to 1 on the bar, stays there.
BarRange zoom_bar(BarRange now, int64_t length_ms, double pointer, int notches);
BarRange follow_bar(BarRange now, int64_t length_ms, int64_t at_ms);      // whole stretches on or back, until `at_ms` shows
BarRange slide_bar(BarRange now, int64_t length_ms, double strip_share);  // its middle goes there, of the whole clip
float bar_share(BarRange r, int64_t ms);  // under 0 or over 1: it is not in the stretch
int64_t bar_ms(BarRange r, double share);

}  // namespace javil
