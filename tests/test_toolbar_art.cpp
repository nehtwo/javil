#include <set>

#include "check.h"
#include "core/pixelart.h"  // bgra
#include "core/toolbar_art.h"

using namespace javil;

namespace {

constexpr float kZooms[] = {1.0f, 1.5f, 2.0f, 3.0f, 4.0f};

std::vector<uint32_t> part(const BarPicture& p, RectI r) {
  std::vector<uint32_t> out;
  for (int y = r.t; y < r.b; ++y)
    for (int x = r.l; x < r.r; ++x) out.push_back(p.px[size_t(y) * size_t(p.w) + size_t(x)]);
  return out;
}
int count(const std::vector<uint32_t>& v, Rgb c) {
  int n = 0;
  for (uint32_t p : v) n += p == bgra(c);
  return n;
}

}  // namespace

TEST(toolbar_picture_is_the_toolbars_size_and_solid) {
  for (float z : kZooms)
    for (bool live : {false, true}) {
      const BarPicture p = toolbar_picture({live}, z, ThemeId::Monochrome);
      const Size sz = toolbar_size(z, live);
      CHECK(p.w == sz.w && p.h == sz.h && p.px.size() == size_t(p.w) * size_t(p.h));
      for (uint32_t c : p.px) CHECK((c >> 24) == 255);
    }
}

TEST(toolbar_picture_has_an_icon_on_every_button) {
  for (float z : kZooms)
    for (bool live : {false, true}) {
      const BarPicture p = toolbar_picture({live}, z, ThemeId::Monochrome);
      const auto rects = toolbar_buttons({0, 0, p.w, p.h}, z, live);
      const ToolbarSlots sl = toolbar_slots(live);
      std::set<std::vector<uint32_t>> icons;
      for (int i = 0; i < sl.n; ++i) {
        const RectI r = rects[size_t(sl.b[i])];
        const int m = int(6 * z);
        const auto v = part(p, {r.l + m, r.t + m, r.r - m, r.b - m});
        const int ink = count(v, Rgb{0, 0, 0});
        CHECK(ink * 20 > int(v.size()) && ink * 10 < 8 * int(v.size()));
        icons.insert(v);
      }
      CHECK_EQ(int(icons.size()), sl.n);
    }
}

TEST(toolbar_picture_changes_only_the_button_pointed_at) {
  for (float z : kZooms) {
    const BarPicture plain = toolbar_picture({}, z, ThemeId::Paper);
    ToolbarLook look;
    look.hover = int(Btn::Save);
    const BarPicture hover = toolbar_picture(look, z, ThemeId::Paper);
    const RectI r = toolbar_buttons({0, 0, plain.w, plain.h}, z, false)[size_t(Btn::Save)];
    bool inside = false, outside = false;
    for (int y = 0; y < plain.h; ++y)
      for (int x = 0; x < plain.w; ++x) {
        const size_t i = size_t(y) * size_t(plain.w) + size_t(x);
        if (plain.px[i] == hover.px[i]) continue;
        (x >= r.l && x < r.r && y >= r.t && y < r.b ? inside : outside) = true;
      }
    CHECK(inside && !outside);
  }
}

TEST(toolbar_picture_tells_chosen_pointed_at_and_faint_apart) {
  const float z = 1.0f;
  const RectI bar{0, 0, toolbar_size(z, true).w, toolbar_size(z, true).h};
  const auto rects = toolbar_buttons(bar, z, true);
  ToolbarLook hover{true}, chosen{true}, faint{true};
  hover.hover = chosen.chosen = int(Btn::Draw);
  faint.can_undo = faint.can_clear = false;
  const auto pic = [&](const ToolbarLook& l, Btn b) { return part(toolbar_picture(l, z, ThemeId::Blood), rects[size_t(b)]); };
  CHECK(pic(hover, Btn::Draw) != pic(chosen, Btn::Draw));
  CHECK(pic({true}, Btn::Draw) != pic(chosen, Btn::Draw));
  const Rgb ink = bar_inks(ThemeId::Blood).ink;
  for (Btn b : {Btn::Undo, Btn::Clear}) CHECK(count(pic(faint, b), ink) * 3 < 2 * count(pic({true}, b), ink));
  faint.hover = int(Btn::Undo);  // nothing to undo: pointing at it shows nothing
  ToolbarLook still = faint;
  still.hover = -1;
  CHECK(pic(faint, Btn::Undo) == pic(still, Btn::Undo));
}

TEST(toolbar_faces_and_icons_read_on_every_theme) {
  for (int i = 0; i < kThemeCount; ++i) {
    const BarInks c = bar_inks(ThemeId(i));
    CHECK(contrast_ratio(c.ground, c.ink) > 4.5);
    CHECK(contrast_ratio(c.face_light, c.face_dark) > 3.0);
    CHECK(contrast_ratio(c.face_light, Rgb{0, 0, 0}) > contrast_ratio(c.face_dark, Rgb{0, 0, 0}));
    CHECK(contrast_ratio(blend(c.ground, c.ink, 0.25f), c.ink) > 2.5);  // text on a pointed-at chip
  }
  const BarPicture p = toolbar_picture({}, 1.0f, ThemeId::Monochrome);
  const auto left = part(p, {8, 8, 50, 44}), right = part(p, {p.w - 50, 8, p.w - 8, 44});
  CHECK(left != right);
  for (const auto& f : {left, right}) CHECK(count(f, Rgb{255, 255, 255}) * 3 > int(f.size()));  // mostly lit
}

TEST(timeline_play_and_pause_differ) {
  auto shown = [](bool playing, bool hover) {
    BarPicture p = bar_plate(612, 52, 1.0f, ThemeId::Terminal, true);
    draw_play(p, {6, 4, 46, 48}, playing, hover, 1.0f, ThemeId::Terminal);
    return p.px;
  };
  CHECK(shown(true, false) != shown(false, false) && shown(true, true) != shown(true, false));
}
