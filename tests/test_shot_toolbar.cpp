#include <utility>
#include <vector>

#include "check.h"
#include "core/shot_toolbar.h"

using namespace javil;

namespace {

std::vector<Btn> order(bool live) {
  const ToolbarSlots sl = toolbar_slots(live);
  return std::vector<Btn>(sl.b, sl.b + sl.n);
}
bool empty_rect(RectI r) { return r.w() <= 0 || r.h() <= 0; }

}  // namespace

TEST(toolbar_live_slots) {
  CHECK((order(true) ==
         std::vector<Btn>{Btn::Draw, Btn::Marker, Btn::Text, Btn::Shape, Btn::Eraser, Btn::Undo, Btn::Clear}));
  CHECK((order(false) == std::vector<Btn>{Btn::Draw, Btn::Marker, Btn::Text, Btn::Shape, Btn::Eraser, Btn::Undo,
                                          Btn::Save, Btn::Copy, Btn::Print, Btn::Google, Btn::Share, Btn::Close}));
}

TEST(toolbar_live_buttons) {
  for (float scale : {1.0f, 1.5f, 2.0f}) {
    const float zoom = toolbar_zoom(scale);
    const Size sz = toolbar_size(scale, true);
    const RectI bar{100, 200, 100 + sz.w, 200 + sz.h};
    const auto b = toolbar_buttons(bar, zoom, true);
    for (Btn out : {Btn::Save, Btn::Copy, Btn::Print, Btn::Google, Btn::Share, Btn::Close})
      CHECK(empty_rect(b[size_t(out)]));  // no output buttons while recording
    int left = bar.l;
    for (Btn in : order(true)) {  // shown left to right, on the bar
      const RectI r = b[size_t(in)];
      CHECK(!empty_rect(r));
      CHECK(r.l >= left && r.r <= bar.r && r.t >= bar.t && r.b <= bar.b);
      left = r.r;
      CHECK(toolbar_button_at(b, (r.l + r.r) / 2, (r.t + r.b) / 2) == int(in));
    }
  }
}

TEST(toolbar_editor_never_shows_clear) {
  const float zoom = toolbar_zoom(1.0f);
  const Size sz = toolbar_size(1.0f);
  const RectI bar{0, 0, sz.w, sz.h};
  const auto b = toolbar_buttons(bar, zoom, false);
  CHECK(empty_rect(b[size_t(Btn::Clear)]));
  bool clear_hit = false, any_hit = false;
  for (int y = bar.t - 4; y < bar.b + 4; ++y)
    for (int x = bar.l - 4; x < bar.r + 4; ++x) {
      const int at = toolbar_button_at(b, x, y);
      clear_hit = clear_hit || at == int(Btn::Clear);
      any_hit = any_hit || at >= 0;
    }
  CHECK(!clear_hit);
  CHECK(any_hit);
  for (Btn in : order(false)) {
    const RectI r = b[size_t(in)];
    CHECK(!empty_rect(r));
    CHECK(toolbar_button_at(b, (r.l + r.r) / 2, (r.t + r.b) / 2) == int(in));
  }
  CHECK(toolbar_button_at(b, -10, -10) == -1);
}

TEST(toolbar_clear_tip_and_tool) {
  CHECK(button_tip(Btn::Clear) == L"CLEAR ALL");
  CHECK(button_tip(Btn::Clear, true) == L"CLEAR ALL");
  CHECK(tool_of(Btn::Clear) == ShotTool::None);
  CHECK(tool_of(Btn::Eraser) == ShotTool::Eraser);
  CHECK(button_tip(Btn::Save, true) == L"SAVE GIF  CTRL+S");
}

TEST(toolbar_live_is_narrower) {
  for (float scale : {1.0f, 1.25f, 1.5f, 2.0f, 3.0f}) {
    const Size live = toolbar_size(scale, true), editor = toolbar_size(scale, false);
    CHECK(live.w < editor.w);
    CHECK_EQ(live.h, editor.h);
    CHECK(live.w > 0 && live.h > 0);
  }
  CHECK_EQ(toolbar_cell(1.0f), 2);  // never under 2 px per cell
  CHECK_EQ(toolbar_cell(0.5f), 2);
  CHECK_EQ(toolbar_cell(2.0f), 4);
}

TEST(toolbar_zoom_keeps_the_lines_even) {
  const std::pair<float, float> want[] = {{0.5f, 1.0f}, {1.0f, 1.0f}, {1.25f, 1.5f}, {1.5f, 1.5f}, {1.75f, 2.0f},
                                          {2.0f, 2.0f}, {2.5f, 3.0f}, {3.0f, 3.0f},  {4.0f, 4.0f}, {5.0f, 4.0f}};
  for (const auto& [scale, zoom] : want) CHECK_EQ(toolbar_zoom(scale), zoom);
  CHECK(toolbar_size(1.0f).w == 612 && toolbar_size(1.0f).h == 52);
  CHECK(toolbar_size(1.5f).w == 918 && toolbar_size(1.5f).h == 78);
}

TEST(shot_copy_closes_the_screenshot_editor_only) {
  CHECK(closes_editor(Btn::Copy));
  CHECK(!closes_editor(Btn::Copy, true));
  CHECK(closes_editor(Btn::Close));
  CHECK(closes_editor(Btn::Close, true));
  for (Btn b : {Btn::Save, Btn::Print, Btn::Google, Btn::Share, Btn::Undo, Btn::Draw}) {
    CHECK(!closes_editor(b));
    CHECK(!closes_editor(b, true));
  }
}
