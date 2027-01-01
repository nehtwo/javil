#include <vector>

#include "check.h"
#include "core/cover.h"

using namespace javil;

TEST(cover_by_other_windows) {
  const RectI r{100, 100, 500, 300};
  CHECK(!fully_covered(r, {}));
  CHECK(fully_covered(r, {{0, 0, 1920, 1080}}));
  CHECK(fully_covered(r, {r}));
  CHECK(!fully_covered(r, {{100, 100, 499, 300}}));                                            // a column shows
  CHECK(!fully_covered(r, {{0, 0, 1920, 150}, {0, 151, 1920, 1080}}));                         // a row between two
  CHECK(fully_covered(r, {{0, 0, 300, 1080}, {300, 0, 1920, 1080}}));                          // two side by side
  CHECK(fully_covered(r, {{200, 150, 400, 250}, {0, 0, 1920, 150}, {0, 250, 1920, 1080}, {0, 0, 200, 1080}, {400, 0, 1920, 1080}}));
  CHECK(!fully_covered(r, {{0, 0, 1920, 150}, {0, 250, 1920, 1080}, {0, 0, 200, 1080}, {400, 0, 1920, 1080}}));  // a hole
  CHECK(!fully_covered(r, {{600, 0, 900, 900}}));
  CHECK(fully_covered({5, 5, 5, 9}, {}));  // nothing of it to see
}
