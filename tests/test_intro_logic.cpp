#include <algorithm>
#include <cmath>

#include "check.h"
#include "core/intro_logic.h"
#include "core/wordmark.h"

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

TEST(intro_hover_grows_and_returns) {
  float h = 0.0f;
  for (int i = 0; i < 40; ++i) h = approach_hover(h, true, 16);
  CHECK(h == 1.0f);
  for (int i = 0; i < 40; ++i) h = approach_hover(h, false, 16);
  CHECK(h == 0.0f);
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

TEST(intro_logo_unit_fits_the_width) {
  CHECK_EQ(intro_logo_unit(600, 78, 0.66f), 5);  // 0.66 * 600 / 78 = 5.07
  CHECK_EQ(intro_logo_unit(50, 78, 0.66f), 1);
}

namespace {
int tablet_ink(const TabletCells& c, int l, int t, int r, int b) {
  int n = 0;
  for (int y = t; y < b; ++y)
    for (int x = l; x < r; ++x) n += c.px[size_t(y) * size_t(c.w) + size_t(x)] == 1;
  return n;
}
TabletCells tablet(float hover, float press, int w = 364, int h = 80) {
  TabletLook look;
  look.hover = hover, look.press = press;
  return tablet_cells(look, w, h);
}
}  // namespace

TEST(intro_tablet_is_carved_from_left_to_right) {
  const int w = 364, h = 80;
  TabletLook none, half;
  none.progress = 0.0f, half.progress = 0.5f;
  none.word = half.word = 0.0f;
  const TabletCells n = tablet_cells(none, w, h), m = tablet_cells(half, w, h);
  CHECK_EQ(int(m.px.size()), w * h);
  for (uint8_t c : n.px) CHECK_EQ(int(c), 0);  // bare stone at first
  CHECK(tablet_ink(m, 0, 0, w / 2 - 20, h) > 500);
  for (int y = 0; y < h; ++y)
    for (int x = w / 2 + 20; x < w; ++x) CHECK_EQ(int(m.px[size_t(y) * size_t(w) + size_t(x)]), 0);
}

TEST(intro_tablet_word_dithers_in) {
  TabletLook look;
  look.word = 0.0f;
  const TabletCells bare = tablet_cells(look, 364, 80);
  look.word = 0.5f;
  const TabletCells some = tablet_cells(look, 364, 80);
  const TabletCells full = tablet(0, 0);
  auto ink = [](const TabletCells& c) { return tablet_ink(c, c.word_l, c.word_t, c.word_l + c.word_w, c.word_t + c.word_h); };
  CHECK(ink(bare) * 10 < ink(full));
  CHECK(ink(some) > ink(bare) && ink(some) < ink(full));
  // On stone kept clear of the picture's plants.
  for (int y = full.word_t; y < full.word_t + full.word_h; ++y)
    for (int x = full.word_l; x < full.word_l + full.word_w; ++x) CHECK(full.px[size_t(y) * 364 + size_t(x)] != 0);
}

TEST(intro_tablet_edge_is_worn_not_ruled) {
  for (int h : {52, 60, 80}) {
    const int w = h * 9 / 2;
    const TabletCells c = tablet(0, 0, w, h);
    // The first inked row of each column along the top, away from the corners.
    int lo = h, hi = 0, run = 0, longest = 0, last = -1;
    for (int x = w / 8; x < w - w / 8; ++x) {
      int y = 0;
      while (y < h / 2 && c.px[size_t(y) * size_t(w) + size_t(x)] != 1) ++y;
      lo = std::min(lo, y), hi = std::max(hi, y);
      run = y == last ? run + 1 : 1;
      last = y;
      longest = std::max(longest, run);
    }
    CHECK(hi - lo >= 3);
    CHECK(longest < w / 6);
  }
}

TEST(intro_tablet_stands_out_and_sinks_when_pressed) {
  for (int h : {52, 60, 80}) {
    const int w = h * 9 / 2, band = h / 5;
    const TabletCells rest = tablet(0, 0, w, h), hover = tablet(1, 0, w, h), down = tablet(1, 1, w, h);
    auto top = [&](const TabletCells& c) { return tablet_ink(c, w / 5, 0, w - w / 5, band); };
    auto foot = [&](const TabletCells& c) { return tablet_ink(c, w / 5, h - band, w - w / 5, h); };
    CHECK(2 * foot(rest) > 3 * top(rest));  // lit from above: the shadow is at its foot
    CHECK(foot(hover) > foot(rest));    // pointed at, it stands out further
    CHECK(top(down) > 2 * top(rest));   // sunk, the stone above shades it
    CHECK(foot(down) < foot(rest));
    // What is carved on it goes in with it.
    CHECK(down.word_l > rest.word_l && down.word_t > rest.word_t);
  }
}

TEST(intro_dust_keeps_the_banners_grain) {
  CHECK_EQ(intro_dot(645), 1);
  CHECK_EQ(intro_dot(866), 2);
  CHECK_EQ(intro_dot(1290), 3);
  const IntroPlaces d = intro_places(915);
  CHECK_EQ(d.logo_t, int(std::lround(kDustLogoTop * 915)));
  CHECK_EQ(d.tablet_t, int(std::lround(kDustTabletTop * 915)));
}

TEST(intro_tablet_keeps_every_pixel_of_its_words) {
  // Any window from a 720-line screen's to an 8K one's: the slab's cells are fine enough for the letters.
  for (int win = 421; win <= 2700; win += 7) {
    const int art = std::max(1, int(std::lround(float(win) / 452.0f))), dot = tablet_dot(win, art);
    CHECK(dot >= 1 && dot <= art);
    const int w = int(std::lround(kDustTabletWidth * float(win) / float(dot)));
    const int h = int(std::lround(kDustTabletHeight * float(win) * 1280.0f / 905.0f / float(dot)));
    const TabletCells c = tablet(0, 0, w, h);
    CHECK(c.word_w >= memento_word().width() && c.word_h >= memento_word().rows);
    CHECK(c.word_w * 2 % memento_word().width() == 0);  // whole or half steps, so strokes stay even
    CHECK(c.word_l >= 8 && c.word_l + c.word_w <= w - 13);
    CHECK(c.word_t >= 6 && c.word_t + c.word_h <= h - 11);
  }
  CHECK_EQ(tablet_dot(1290, 3), 3);  // the picture's own where that will do
  CHECK_EQ(tablet_dot(716, 2), 1);
}

TEST(intro_tablet_survives_tiny_sizes) {
  for (int h : {1, 14, 41})
    for (float press : {0.0f, 0.5f, 1.0f}) {
      const TabletCells c = tablet(1, press, 24, h);
      CHECK_EQ(int(c.px.size()), c.w * c.h);
    }
}

TEST(intro_tablet_press_goes_in_and_springs_back) {
  TabletPress p;
  p.down();
  p.step(true, kIntroPressMs / 2, true);
  CHECK(p.amount > 0.3f && p.amount < 0.7f);
  CHECK(!p.go());
  p.step(true, kIntroPressMs, true);
  CHECK(p.amount == 1.0f);
  CHECK(!p.go());  // held, not let go yet
  p.step(false, 1000, true);  // slid off it
  CHECK(p.amount == 0.0f);
  p.up(false);
  p.step(true, 1000, true);
  CHECK(p.amount == 0.0f);
  CHECK(!p.go() && !p.moving(true));
}

TEST(intro_tablet_press_opens_once_it_is_all_the_way_in) {
  TabletPress p;
  p.down();
  p.up(true);  // a quick click still goes all the way in first
  CHECK(!p.go() && p.moving(false));
  p.step(false, kIntroPressMs / 2, true);
  CHECK(!p.go());
  p.step(false, kIntroPressMs, true);
  CHECK(p.go());
  TabletPress key;  // Enter or Space
  key.choose();
  key.step(false, 1, false);  // no animations: straight in
  CHECK(key.go());
  TabletPress stray;  // let go of without having been pressed
  stray.up(true);
  stray.step(true, 1000, true);
  CHECK(!stray.go());
}

namespace {

// Ink among the cells of a cut word that lie inside its letters (`in`) or outside them.
struct CutShare {
  int in = 0, in_ink = 0, out = 0, out_ink = 0;
};
CutShare cut_share(const CutCells& c, const PixelWord& w, int cols, int rows) {
  CutShare s;
  for (int y = 0; y < c.h; ++y)
    for (int x = 0; x < c.w; ++x) {
      const int cx = x - c.pad, cy = y - c.pad;
      const bool in = cx >= 0 && cy >= 0 && cx < cols && cy < rows && w.at(cx * w.width() / cols, cy * w.rows / rows);
      const bool on = c.px[size_t(y) * size_t(c.w) + size_t(x)] != 0;
      (in ? s.in : s.out) += 1;
      (in ? s.in_ink : s.out_ink) += on;
    }
  return s;
}

}  // namespace

TEST(cut_word_reads_at_every_size) {
  const PixelWord& w = javil_wordmark();
  for (float per : {2.0f, 2.67f, 3.4f, 4.0f}) {
    const int cols = int(per * float(w.width())), rows = int(per * float(w.rows));
    const CutCells c = cut_word_cells(w, cols, rows, 111, 306);
    CHECK_EQ(int(c.px.size()), c.w * c.h);
    CHECK_EQ(c.w, cols + 2 * c.pad);
    CHECK_EQ(c.h, rows + 2 * c.pad);
    const CutShare s = cut_share(c, w, cols, rows);
    CHECK(s.in_ink > s.in * 58 / 100 && s.in_ink < s.in * 90 / 100);  // dark, but the stone shows in its face
    CHECK(s.out_ink > 0 && s.out_ink < s.out * 9 / 100);              // a little grime about it, no more
    // The bowl of the "a" and the gap in the "J" stay open.
    auto ink = [&](int l, int t, int r, int b) {  // in font pixels
      int n = 0, on = 0;
      for (int y = int(float(t) * per) + 1; y < int(float(b) * per); ++y)
        for (int x = int(float(l) * per) + 1; x < int(float(r) * per) - 1; ++x, ++n)
          on += c.px[size_t(y + c.pad) * size_t(c.w) + size_t(x + c.pad)] != 0;
      return n ? float(on) / float(n) : 0.0f;
    };
    CHECK(ink(29, 12, 33, 20) < 0.25f);
    CHECK(ink(24, 0, 44, 6) < 0.05f);
  }
}

TEST(cut_word_has_worn_edges_and_sinks_away_from_the_light) {
  const PixelWord& w = javil_wordmark();
  const int per = 4, cols = w.width() * per, rows = w.rows * per;
  const CutCells c = cut_word_cells(w, cols, rows, 0, 0);
  auto on = [&](int x, int y) { return c.px[size_t(y + c.pad) * size_t(c.w) + size_t(x + c.pad)] != 0; };
  // Down the straight left side of the "l" the edge wanders instead of following a ruler.
  std::vector<int> firsts;
  int left = 0, right = 0;
  for (int y = 9 * per; y < 20 * per; ++y) {
    int x = 70 * per;
    while (x < 76 * per && !(on(x, y) && on(x + 1, y))) ++x;
    if (std::find(firsts.begin(), firsts.end(), x) == firsts.end()) firsts.push_back(x);
    for (int i = 0; i < 5; ++i) left += on(72 * per + i, y), right += on(76 * per - 3 - i, y);  // short of the outline
  }
  CHECK(firsts.size() >= 3);
  CHECK(left * 10 > right * 13);  // the side toward the light lies in shade
}

TEST(cut_word_survives_odd_sizes) {
  CHECK(cut_word_cells(javil_wordmark(), 0, 0, 0, 0).px.empty());
  CHECK(!cut_word_cells(javil_wordmark(), 20, 8, 0, 0).px.empty());
}

TEST(cut_word_keeps_two_and_a_half_cells_to_a_font_pixel) {
  CHECK_EQ(cut_word_dot(8, 3), 3);  // the art's own grain where it can carry the letters
  CHECK_EQ(cut_word_dot(6, 2), 2);
  CHECK_EQ(cut_word_dot(4, 2), 1);  // finer where it cannot
  CHECK_EQ(cut_word_dot(1, 1), 1);
  CHECK_EQ(cut_word_dot(1, 0), 1);
}

TEST(intro_frames_keep_to_whole_refreshes) {
  const auto refreshes = [](double hz, double least) { return frame_wait_ms(hz, least) * hz / 1000 + 0.5; };
  const auto is = [](double a, double b) { return std::abs(a - b) < 1e-6; };
  CHECK(is(refreshes(60, 7), 1));
  CHECK(is(refreshes(144, 7), 1));  // 6.94 ms is near enough
  CHECK(is(refreshes(165, 7), 2));
  CHECK(is(refreshes(240, 7), 2));
  CHECK(is(refreshes(270, 7), 2));
  CHECK(is(refreshes(270, 15), 4));
  CHECK(is(refreshes(30, 15), 1));
  CHECK(is(frame_wait_ms(0, 7), frame_wait_ms(60, 7)));  // the screen does not say
  CHECK(is(frame_wait_ms(1, 7), frame_wait_ms(60, 7)));
}
