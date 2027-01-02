#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "check.h"
#include "core/gabriel.h"
#include "core/intro_plates.h"
#include "core/pixel_font.h"

using namespace javil;

namespace {
constexpr IntroScene kSix[] = {IntroScene::Arch,       IntroScene::Press,  IntroScene::Light,
                               IntroScene::Altarpiece, IntroScene::Spoken, IntroScene::Manuscript};

// A picture of even stripes in the real one's size.
const ToneMap& stripes() {
  static std::vector<uint8_t> packed(size_t(kArtW) * kArtH / 2);
  for (size_t i = 0; i < packed.size(); ++i) packed[i] = i / 3 % 2 ? 0xFF : 0x00;
  static const ToneMap m{kArtW, kArtH, packed.data()};
  return m;
}

Size cells(Size work, IntroScene s) {
  const Size w = plate_window_size(work, s);
  const int c = plate_cell(w.w, s);
  return {w.w / c, w.h / c};
}
constexpr Size kWorks[] = {{1366, 728}, {1920, 1040}, {2560, 1400}, {3840, 2100}};
}  // namespace

TEST(intro_picks_each_of_the_six_and_never_the_last_one_again) {
  for (int last = -1; last < kPlateCount; ++last) {
    std::array<int, kPlateCount> seen{};
    int dust = 0;
    for (uint32_t r = 0; r < 25 * 60; ++r) {
      const IntroScene s = next_intro_scene(last, r);
      if (s == IntroScene::Dust) ++dust;
      else ++seen[size_t(s)];
    }
    CHECK_EQ(dust, 60);  // once in 25, as ever
    for (int i = 0; i < kPlateCount; ++i) {
      if (i == last) CHECK_EQ(seen[size_t(i)], 0);
      else CHECK_EQ(seen[size_t(i)], 24 * 60 / (last < 0 ? kPlateCount : kPlateCount - 1));
    }
  }
}

TEST(intro_scene_names_go_both_ways) {
  for (IntroScene s : kSix) CHECK(parse_intro_scene(intro_scene_name(s)) == s);
  CHECK(parse_intro_scene(L"dust") == IntroScene::Dust);
  CHECK(!parse_intro_scene(L"annunciation"));
  CHECK(!parse_intro_scene(L""));
}

TEST(plate_windows_fit_the_work_area_in_whole_cells) {
  for (IntroScene s : kSix)
    for (Size work : kWorks) {
      const Size w = plate_window_size(work, s);
      const int c = plate_cell(w.w, s);
      CHECK(w.w <= work.w && w.h <= work.h);
      CHECK_EQ(w.w % c, 0);
      CHECK_EQ(w.h % c, 0);
      CHECK_EQ(w.w > w.h, plate_is_wide(s));
      CHECK(w.w / c >= 400);
    }
}

TEST(plate_words_fit_their_place_at_every_size) {
  for (IntroScene s : kSix)
    for (Size work : kWorks) {
      const Size z = cells(work, s);
      IntroPlate plate(s, z.w, z.h, nullptr);
      for (int q = 0; q < int(gabriel_quotes().size()); ++q) {
        PlateView v;
        v.s = 9;
        v.quote = q;
        plate.draw(v);
        const RectI b = plate.button(), t = plate.words();
        CHECK(b.w() > 80 && b.h() > 24 && b.l >= 0 && b.t >= 0 && b.r <= z.w && b.b <= z.h);
        CHECK(t.w() > 0 && t.l >= 0 && t.t >= 0 && t.r <= z.w && t.b <= z.h);
        CHECK(t.b <= b.t || t.r <= b.l);
        if (s == IntroScene::Spoken) continue;  // its banner takes the words' size
        for (bool ref : {true, false}) {
          if (ref != (s != IntroScene::Manuscript)) continue;
          const FittedText f = fit_text(gabriel_quotes()[size_t(q)].text, t.w(), t.h(), 1, ref);
          CHECK(f.w <= t.w() && f.h <= t.h());
        }
      }
    }
}

TEST(plates_open_settle_and_leave) {
  for (IntroScene s : kSix) {
    const Size z = cells({1920, 1040}, s);
    IntroPlate plate(s, z.w, z.h, &stripes());
    PlateView v;
    v.s = 0;
    const auto start = plate.draw(v);
    CHECK_EQ(start.size(), size_t(z.w) * size_t(z.h));
    if (s != IntroScene::Altarpiece) CHECK_EQ(plate.button().w(), 0);  // nothing to click yet
    v.s = 1.3;
    const auto on_the_way = plate.draw(v);
    v.s = kPlateOpen;
    const auto open = plate.draw(v);
    CHECK(start != on_the_way && on_the_way != open);
    v.pointed = true;
    CHECK(plate.draw(v) != open);  // the button answers
    v.pointed = false;
    CHECK(plate.draw(v) == open);
    v.out_s = 0;
    CHECK(plate.draw(v) == open);  // it goes on from what was there
    v.out_s = kPlateMelt + 0.1;
    const uint8_t name = s != IntroScene::Light;  // the Light ends in the dark
    const auto alone = plate.draw(v);
    const auto ink = std::count(alone.begin(), alone.end(), name);
    CHECK(ink > 0 && ink < std::ptrdiff_t(alone.size()) / 4);  // just the wordmark
    v.out_s = kPlateOut;
    const auto gone = plate.draw(v);
    CHECK_EQ(std::count(gone.begin(), gone.end(), name), 0);
    v.out_s = -1;
    CHECK(plate.draw(v) == open);
  }
}

TEST(plate_light_follows_the_pointer) {
  const Size z = cells({1920, 1040}, IntroScene::Light);
  IntroPlate plate(IntroScene::Light, z.w, z.h, nullptr);
  IntroPlate drawn(IntroScene::Light, z.w, z.h, &stripes());
  PlateView v;
  v.s = 9;
  const auto without = drawn.draw(v);
  v.light = 1, v.light_x = float(z.w) * 0.12f, v.light_y = float(z.h) * 0.5f;
  const auto with = drawn.draw(v);
  const size_t at = size_t(int(v.light_y) * z.w + int(v.light_x));
  int before = 0, after = 0;
  for (size_t i = at - 20; i < at + 20; ++i) before += without[i], after += with[i];
  CHECK(after < before);
}

TEST(plates_survive_tiny_sizes) {
  for (IntroScene s : kSix)
    for (Size z : {Size{1, 1}, Size{40, 30}, Size{200, 283}}) {
      IntroPlate plate(s, z.w, z.h, &stripes());
      for (double t : {0.0, 1.0, 2.2, 9.0}) {
        PlateView v;
        v.s = t;
        CHECK_EQ(plate.draw(v).size(), size_t(z.w) * size_t(z.h));
        v.out_s = 1;
        plate.draw(v);
      }
    }
}

TEST(pixel_font_wraps_and_fits) {
  const auto lines = wrap_words(L"Hail, full of grace", 10);
  CHECK_EQ(lines.size(), size_t(2));
  CHECK(lines[0] == L"Hail, full" && lines[1] == L"of grace");
  CHECK(!pixel_font_at(L' ', 3, 5));
  CHECK(pixel_font_at(L'H', 1, 6));
  CHECK_EQ(fit_text(L"Hail", 400, 100, 2, true).unit, 2);
  const FittedText f = fit_text(L"blessed art thou among women, Mary", 7 * 30, 100, 1, false);
  CHECK_EQ(f.lines.size(), size_t(2));
  CHECK(f.lines[1].size() >= 12);  // not just the last word
  CHECK_EQ(fit_text(L"Hail", 30, 100, 2, true).unit, 1);
}
