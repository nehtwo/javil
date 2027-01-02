#include "core/bar_zoom.h"

#include <algorithm>
#include <cmath>

namespace javil {
namespace {

BarRange placed(int64_t from, int64_t span, int64_t length) {
  from = std::clamp<int64_t>(from, 0, length - span);
  return {from, from + span};
}

}  // namespace

bool bar_zooms(int64_t length) { return length > kBarZoomsMs; }

BarRange zoom_bar(BarRange now, int64_t length, double pointer, int notches) {
  if (!bar_zooms(length)) return {0, length};
  const double wanted = double(now.to - now.from) * std::pow(1.5, -notches);
  const int64_t span = std::llround(std::clamp(wanted, double(kBarLeastMs), double(length)));
  return placed(bar_ms(now, pointer) - std::llround(pointer * double(span)), span, length);
}

BarRange follow_bar(BarRange now, int64_t length, int64_t at) {
  const int64_t span = now.to - now.from;
  if (span <= 0 || (at >= now.from && at < now.to)) return now;
  return placed(now.from + int64_t(std::floor(double(at - now.from) / double(span))) * span, span, length);
}

BarRange slide_bar(BarRange now, int64_t length, double share) {
  const int64_t span = now.to - now.from;
  return placed(std::llround(share * double(length)) - span / 2, span, length);
}

float bar_share(BarRange r, int64_t ms) { return r.to > r.from ? float(double(ms - r.from) / double(r.to - r.from)) : 0.0f; }
int64_t bar_ms(BarRange r, double share) { return r.from + std::llround(share * double(r.to - r.from)); }

}  // namespace javil
