#include <cmath>

#include "check.h"
#include "core/intro_logic.h"

using namespace javil;

TEST(intro_load_progress_runs_2500_ms_and_never_goes_back) {
  CHECK(load_progress(0) == 0.0f);
  CHECK(load_progress(kIntroLoadMs) == 1.0f);
  CHECK(load_progress(kIntroLoadMs + 5000) == 1.0f);
  CHECK_EQ(kIntroLoadMs, 2500);
  float last = 0.0f;
  for (int ms = 0; ms <= kIntroLoadMs; ms += 10) {
    const float p = load_progress(ms);
    CHECK(p >= last);
    last = p;
  }
}

TEST(intro_hover_grows_pulses_and_returns) {
  float h = 0.0f;
  for (int i = 0; i < 40; ++i) h = approach_hover(h, true, 16);
  CHECK(h == 1.0f);
  CHECK(scroll_scale(1.0f, 0, false) > 1.05f);
  CHECK(scroll_scale(1.0f, kIntroPulsePeriodMs / 4, true) > scroll_scale(1.0f, 3 * kIntroPulsePeriodMs / 4, true));
  for (int i = 0; i < 40; ++i) h = approach_hover(h, false, 16);
  CHECK(h == 0.0f);
  CHECK(scroll_scale(0.0f, 123, true) == 1.0f);  // back to its original size
}

TEST(intro_window_keeps_the_art_aspect) {
  const Size s = intro_window_size({2560, 1400}, 3);
  CHECK(s.w % 3 == 0 && s.h % 3 == 0);
  CHECK(s.h <= 1400 * 0.88 + 1);
  CHECK(std::abs(double(s.w) / s.h - double(kArtW) / kArtH) < 0.01);
  const Size narrow = intro_window_size({700, 1400}, 2);  // width-bound
  CHECK(narrow.w <= 700);
}

TEST(intro_zoom_moves_to_the_centre_and_dissolves) {
  const ZoomState a = zoom_state(0, 1.5f), b = zoom_state(kIntroZoomMs, 1.5f);
  CHECK(a.scale == 1.0f && a.travel == 0.0f && a.dissolve == 0.0f);
  CHECK(std::abs(b.scale - 1.5f) < 1e-4f && b.travel == 1.0f && b.dissolve == 1.0f);
  CHECK(zoom_end_scale(600, 400) > 1.0f);
  CHECK(zoom_end_scale(600, 1000) == 1.0f);  // never shrinks
}

TEST(intro_scroll_unrolls_with_progress) {
  const ScrollCells closed = scroll_cells(0.0f, 120, 24), half = scroll_cells(0.5f, 120, 24),
                    open = scroll_cells(1.0f, 120, 24);
  CHECK(closed.w < half.w && half.w < open.w);
  CHECK_EQ(open.w, 120);
  CHECK_EQ(closed.parchment_r - closed.parchment_l, 0);
  CHECK(open.parchment_r - open.parchment_l > 100);  // 120 - 2 * 6
  CHECK_EQ(open.h, 26);  // curls plus two shadow rows
  // The sheet: a dark outline along its edge, and mid-toned parchment (lightest and dither mixed) in the middle.
  auto at = [&](int x, int y) { return int(open.px[size_t(y) * size_t(open.w) + size_t(x)]); };
  int light = 0, mid = 0, total = 0;
  const int cy = (open.parchment_t + open.parchment_b) / 2;
  for (int y = cy - 2; y <= cy + 2; ++y)
    for (int x = open.parchment_l + 6; x < open.parchment_r - 6; ++x) {
      light += at(x, y) == 3 ? 1 : 0;
      mid += at(x, y) == 2 ? 1 : 0;
      ++total;
    }
  CHECK(light > total / 5 && mid > total / 10);
  CHECK(double(light + mid) / total > 0.9);  // flecks aside, all parchment
  int dark_edge = 0;
  for (int x = open.parchment_l; x < open.parchment_r; ++x) dark_edge += at(x, open.parchment_t + 1) == 1 ? 1 : 0;
  CHECK(dark_edge > (open.parchment_r - open.parchment_l) / 3);  // the wavy outline passes through this row
  CHECK_EQ(int(open.px[size_t(12) * size_t(open.w)]), 1);  // the left curl's outline
  CHECK_EQ(int(open.px[0]), 0);                          // its rounded corner
}

TEST(intro_logo_unit_fits_the_width) {
  CHECK_EQ(intro_logo_unit(600, 78), 5);  // 0.66 * 600 / 78 = 5.07
  CHECK_EQ(intro_logo_unit(50, 78), 1);
}
