#include "core/cover.h"

#include <algorithm>

namespace javil {

static bool covered_from(RectI r, const std::vector<RectI>& above, size_t i) {
  if (r.w() <= 0 || r.h() <= 0) return true;
  for (; i < above.size(); ++i) {
    const RectI c{std::max(r.l, above[i].l), std::max(r.t, above[i].t), std::min(r.r, above[i].r), std::min(r.b, above[i].b)};
    if (c.w() <= 0 || c.h() <= 0) continue;
    // What it leaves over: above, below, left and right of the common part.
    return covered_from({r.l, r.t, r.r, c.t}, above, i + 1) && covered_from({r.l, c.b, r.r, r.b}, above, i + 1) &&
           covered_from({r.l, c.t, c.l, c.b}, above, i + 1) && covered_from({c.r, c.t, r.r, c.b}, above, i + 1);
  }
  return false;
}

bool fully_covered(RectI r, const std::vector<RectI>& above) { return covered_from(r, above, 0); }

}  // namespace javil
