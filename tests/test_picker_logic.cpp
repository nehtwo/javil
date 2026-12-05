#include "check.h"
#include "core/picker_logic.h"

using namespace javil;

static const std::vector<MonitorInfo> two_mons{{{0, 0, 2560, 1440}, 1, 144, false},
                                               {{339, -1080, 2259, 0}, 2, 60, false}};

TEST(picker_mode_bar_text_exact) {
  CHECK_EQ(mode_bar_text(CaptureMode::Region),
           std::wstring(L"REC MODE  (*) REGION  ( ) DESKTOP  ( ) WINDOW  ( ) SCREEN   [ ESC ]"));
  CHECK_EQ(mode_bar_text(CaptureMode::Screen),
           std::wstring(L"REC MODE  ( ) REGION  ( ) DESKTOP  ( ) WINDOW  (*) SCREEN   [ ESC ]"));
  CHECK_EQ(mode_bar_text(CaptureMode::Window).size(), mode_bar_text(CaptureMode::Desktop).size());
}

TEST(picker_mode_bar_parts) {
  const std::wstring t = mode_bar_text(CaptureMode::Desktop);
  const auto parts = mode_bar_parts();
  CHECK_EQ(parts.size(), size_t(5));
  if (parts.size() != 5) return;
  CHECK_EQ(t.substr(parts[0].begin, parts[0].end - parts[0].begin), std::wstring(L"( ) REGION"));
  CHECK(parts[0].mode == CaptureMode::Region);
  CHECK_EQ(t.substr(parts[1].begin, parts[1].end - parts[1].begin), std::wstring(L"(*) DESKTOP"));
  CHECK(parts[1].mode == CaptureMode::Desktop);
  CHECK(parts[2].mode == CaptureMode::Window);
  CHECK(parts[3].mode == CaptureMode::Screen);
  CHECK_EQ(t.substr(parts[4].begin, parts[4].end - parts[4].begin), std::wstring(L"[ ESC ]"));
  CHECK(!parts[4].mode);
  CHECK_EQ(parts[4].end, t.size());
}

TEST(picker_mode_keys) {
  CHECK(mode_for_key('1') == CaptureMode::Region);
  CHECK(mode_for_key('2') == CaptureMode::Desktop);
  CHECK(mode_for_key('3') == CaptureMode::Window);
  CHECK(mode_for_key('4') == CaptureMode::Screen);
  CHECK(mode_for_key(0x61) == CaptureMode::Region);  // VK_NUMPAD1
  CHECK(mode_for_key(0x64) == CaptureMode::Screen);  // VK_NUMPAD4
  CHECK(!mode_for_key('5'));
  CHECK(!mode_for_key('0'));
  CHECK(!mode_for_key(0x1B));  // VK_ESCAPE
}

TEST(picker_mode_key_round_trip) {
  for (CaptureMode m : {CaptureMode::Region, CaptureMode::Desktop, CaptureMode::Window, CaptureMode::Screen})
    CHECK(mode_from_key(mode_key(m)) == m);
  CHECK_EQ(mode_key(CaptureMode::Desktop), std::wstring_view(L"desktop"));
  CHECK(!mode_from_key(L"Region"));
  CHECK(!mode_from_key(L""));
}

TEST(picker_grip_rects_and_hits) {
  const RectI r{100, 100, 300, 200};
  CHECK(grip_rect(r, Grip::TopLeft, 8) == RectI{96, 96, 104, 104});
  CHECK(grip_rect(r, Grip::BottomRight, 8) == RectI{296, 196, 304, 204});
  CHECK(grip_rect(r, Grip::Right, 8) == RectI{296, 146, 304, 154});
  CHECK(grip_rect(r, Grip::Top, 8) == RectI{196, 96, 204, 104});
  CHECK(grip_at(r, {97, 97}, 8) == Grip::TopLeft);
  CHECK(grip_at(r, {303, 203}, 8) == Grip::BottomRight);
  CHECK(grip_at(r, {300, 150}, 8) == Grip::Right);
  CHECK(grip_at(r, {200, 199}, 8) == Grip::Bottom);
  CHECK(grip_at(r, {200, 150}, 8) == Grip::None);  // inside, off the grips
  CHECK(grip_at(r, {304, 150}, 8) == Grip::None);  // just right of the grip
}

TEST(picker_grip_corner_wins_over_edge) {
  // Tiny rect: the Top grip (centre 104) overlaps the TopLeft grip.
  const RectI r{100, 100, 108, 108};
  CHECK(grip_at(r, {101, 101}, 8) == Grip::TopLeft);
}

TEST(picker_drag_grip_moves_edges) {
  const RectI r{100, 100, 300, 200};
  const RectI clamp{0, 0, 1000, 1000};
  CHECK(drag_grip(r, Grip::Right, {400, 999}, clamp) == RectI{100, 100, 400, 200});
  CHECK(drag_grip(r, Grip::Top, {0, 50}, clamp) == RectI{100, 50, 300, 200});
  CHECK(drag_grip(r, Grip::BottomLeft, {50, 250}, clamp) == RectI{50, 100, 300, 250});
  // Past the opposite edge: flips instead of going negative.
  CHECK(drag_grip(r, Grip::Left, {350, 0}, clamp) == RectI{300, 100, 350, 200});
  // Clamped.
  CHECK(drag_grip(r, Grip::TopRight, {2000, -50}, clamp) == RectI{100, 0, 1000, 200});
}

TEST(picker_region_new_drag_clamps_to_start_monitor) {
  RegionSelect s(CaptureMode::Region, two_mons);
  CHECK(s.press({1000, 100}, 8) == RegionSelect::Press::NewDrag);
  CHECK(s.active());
  s.move({1500, -500});  // into the upper monitor
  CHECK(s.rect() == RectI{1000, 0, 1500, 100});
  s.release({1500, -500});
  CHECK(!s.active());
  CHECK(s.rect() == RectI{1000, 0, 1500, 100});
  CHECK(s.confirmable());
  CHECK(s.clamp_bounds() == two_mons[0].bounds);
}

TEST(picker_desktop_drag_spans_monitors) {
  RegionSelect s(CaptureMode::Desktop, two_mons);
  s.press({1000, 100}, 8);
  s.move({1500, -500});
  s.release({1500, -500});
  CHECK(s.rect() == RectI{1000, -500, 1500, 100});
  CHECK(s.confirmable());
}

TEST(picker_tiny_drag_does_not_confirm) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.press({500, 500}, 8);
  s.move({530, 520});
  CHECK(s.rect() == RectI{500, 500, 530, 520});
  CHECK(!s.confirmable());  // still dragging and too small
  s.release({530, 520});
  CHECK(!s.rect());
  CHECK(!s.confirmable());
  // A plain click.
  s.press({800, 800}, 8);
  s.release({800, 800});
  CHECK(!s.rect());
  CHECK(!s.confirmable());
}

TEST(picker_not_confirmable_while_dragging) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.press({100, 100}, 8);
  s.move({600, 600});
  CHECK(!s.confirmable());
  s.release({600, 600});
  CHECK(s.confirmable());
}

TEST(picker_grip_adjusts_and_undoes_unusable) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.press({100, 100}, 8);
  s.release({500, 400});
  CHECK(s.press({500, 250}, 8) == RegionSelect::Press::Grip);  // Right grip
  s.move({700, 9999});
  CHECK(s.rect() == RectI{100, 100, 700, 400});
  s.release({700, 9999});
  CHECK(s.rect() == RectI{100, 100, 700, 400});
  // Shrinking below 64 px is undone on release.
  CHECK(s.press({700, 250}, 8) == RegionSelect::Press::Grip);
  s.move({120, 250});
  CHECK(s.rect() == RectI{100, 100, 120, 400});
  s.release({120, 250});
  CHECK(s.rect() == RectI{100, 100, 700, 400});
  CHECK(s.confirmable());
}

TEST(picker_drag_inside_moves_selection) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.press({100, 100}, 8);
  s.release({500, 400});
  CHECK(s.hit({300, 250}, 8) == RegionSelect::Press::Move);
  CHECK(s.press({300, 250}, 8) == RegionSelect::Press::Move);
  CHECK(s.active());
  CHECK(s.moving());
  s.move({350, 200});
  CHECK(s.rect() == RectI{150, 50, 550, 350});
  CHECK(!s.confirmable());  // not while moving
  s.release({350, 200});
  CHECK(!s.active());
  CHECK(s.rect() == RectI{150, 50, 550, 350});
  CHECK(s.confirmable());
  // Moved past the monitor's edge, it stops at the edge with its size kept.
  s.press({300, 200}, 8);
  s.release({-5000, 9000});
  CHECK(s.rect() == RectI{0, 1140, 400, 1440});
}

TEST(picker_hit_says_what_a_press_does) {
  RegionSelect s(CaptureMode::Region, two_mons);
  CHECK(s.hit({300, 250}, 8) == RegionSelect::Press::NewDrag);  // nothing selected yet
  s.press({100, 100}, 8);
  CHECK(s.hit({300, 250}, 8) == RegionSelect::Press::NewDrag);  // still dragging
  s.release({500, 400});
  CHECK(s.hit({500, 250}, 8) == RegionSelect::Press::Grip);
  CHECK(s.hit({300, 250}, 8) == RegionSelect::Press::Move);
  CHECK(s.hit({1000, 1000}, 8) == RegionSelect::Press::NewDrag);
  CHECK(s.rect() == RectI{100, 100, 500, 400});  // hit() changes nothing
}

TEST(picker_cursor_follows_what_a_press_does) {
  RegionSelect s(CaptureMode::Region, two_mons);
  CHECK(s.cursor_at({300, 250}, 8) == PickCursor::Cross);
  s.press({100, 100}, 8);
  s.release({500, 400});
  CHECK(s.cursor_at({100, 100}, 8) == PickCursor::SizeNWSE);
  CHECK(s.cursor_at({500, 100}, 8) == PickCursor::SizeNESW);
  CHECK(s.cursor_at({500, 250}, 8) == PickCursor::SizeWE);
  CHECK(s.cursor_at({300, 400}, 8) == PickCursor::SizeNS);
  CHECK(s.cursor_at({300, 250}, 8) == PickCursor::Move);
  CHECK(s.cursor_at({1000, 1000}, 8) == PickCursor::Cross);
  // During a drag the drag's own shape, wherever the pointer is.
  s.press({500, 250}, 8);
  CHECK(s.cursor_at({1000, 1000}, 8) == PickCursor::SizeWE);
  s.release({600, 250});
  s.press({300, 250}, 8);
  CHECK(s.cursor_at({1000, 1000}, 8) == PickCursor::Move);
  s.release({300, 250});
  s.press({2000, 1000}, 8);
  CHECK(s.cursor_at({300, 250}, 8) == PickCursor::Cross);
}

TEST(picker_grip_cursors) {
  CHECK(grip_cursor(Grip::TopLeft) == PickCursor::SizeNWSE);
  CHECK(grip_cursor(Grip::BottomRight) == PickCursor::SizeNWSE);
  CHECK(grip_cursor(Grip::TopRight) == PickCursor::SizeNESW);
  CHECK(grip_cursor(Grip::BottomLeft) == PickCursor::SizeNESW);
  CHECK(grip_cursor(Grip::Left) == PickCursor::SizeWE);
  CHECK(grip_cursor(Grip::Top) == PickCursor::SizeNS);
  CHECK(grip_cursor(Grip::None) == PickCursor::Cross);
}

TEST(picker_move_rect_keeps_size_inside_clamp) {
  const RectI clamp{0, 0, 1000, 800};
  CHECK(move_rect({100, 100, 300, 200}, 50, -20, clamp) == RectI{150, 80, 350, 180});
  CHECK(move_rect({100, 100, 300, 200}, -500, -500, clamp) == RectI{0, 0, 200, 100});
  CHECK(move_rect({100, 100, 300, 200}, 5000, 5000, clamp) == RectI{800, 700, 1000, 800});
  // Too big for the clamp that way: moved as asked on that axis.
  CHECK(move_rect({0, 0, 1200, 100}, 10, 10, clamp) == RectI{10, 10, 1210, 110});
}

TEST(picker_drag_to_the_last_pixel_reaches_the_edge) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.press({2000, 1000}, 8);
  s.release({2559, 1439});  // the last pixel the pointer can reach
  CHECK(s.rect() == RectI{2000, 1000, 2560, 1440});
  // The same for a grip dragged there.
  RegionSelect g(CaptureMode::Region, two_mons);
  g.press({2000, 1000}, 8);
  g.release({2100, 1100});
  CHECK(g.press({2100, 1050}, 8) == RegionSelect::Press::Grip);
  g.release({2559, 1050});
  CHECK(g.rect() == RectI{2000, 1000, 2560, 1100});
  // Desktop mode: the bottom of the upper, shorter monitor too.
  RegionSelect d(CaptureMode::Desktop, two_mons);
  d.press({1000, -900}, 8);
  d.release({1200, -1});
  CHECK(d.rect() == RectI{1000, -900, 1200, 0});
}

TEST(picker_set_settles_a_selection_with_its_clamp) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.set({400, -800, 1400, -200});  // on the upper monitor
  CHECK(!s.active());
  CHECK(s.confirmable());
  CHECK(s.clamp_bounds() == two_mons[1].bounds);
  CHECK(s.press({1400, -500}, 8) == RegionSelect::Press::Grip);
  s.release({9999, -500});
  CHECK(s.rect() == RectI{400, -800, 2259, -200});
  RegionSelect d(CaptureMode::Desktop, two_mons);
  d.set({400, -800, 1400, -200});
  CHECK(d.clamp_bounds() == RectI{0, -1080, 2560, 1440});
}

TEST(picker_min_side_is_configurable) {
  RegionSelect s(CaptureMode::Desktop, two_mons, 4);
  s.press({500, 500}, 8);
  s.release({510, 506});
  CHECK(s.rect() == RectI{500, 500, 510, 506});
  CHECK(s.confirmable());
  s.press({900, 900}, 8);
  s.release({902, 902});
  CHECK(!s.rect());
}

TEST(picker_press_outside_starts_new_drag) {
  RegionSelect s(CaptureMode::Region, two_mons);
  s.press({100, 100}, 8);
  s.release({500, 400});
  CHECK(s.press({1000, 1000}, 8) == RegionSelect::Press::NewDrag);
  s.move({1200, 1200});
  s.release({1200, 1200});
  CHECK(s.rect() == RectI{1000, 1000, 1200, 1200});
  s.clear();
  CHECK(!s.rect());
}

TEST(picker_size_tag_is_even) {
  CHECK_EQ(size_tag_text({0, 0, 1281, 721}), std::wstring(L"1280 × 720"));
  CHECK_EQ(size_tag_text({-10, -10, 54, 54}), std::wstring(L"64 × 64"));
}

TEST(picker_trim_to_chars) {
  CHECK_EQ(trim_to_chars(L"Notepad", 20), std::wstring(L"Notepad"));
  CHECK_EQ(trim_to_chars(L"Notepad", 7), std::wstring(L"Notepad"));
  CHECK_EQ(trim_to_chars(L"Untitled - Notepad", 10), std::wstring(L"Untitle..."));
  CHECK_EQ(trim_to_chars(L"Untitled", 3), std::wstring(L"..."));
  CHECK_EQ(trim_to_chars(L"Untitled", 2), std::wstring(L".."));
  CHECK_EQ(trim_to_chars(L"Untitled", 0), std::wstring(L""));
}

TEST(picker_dim_dot_is_half_checker) {
  CHECK(dim_dot(0, 0, 3));
  CHECK(dim_dot(2, 2, 3));
  CHECK(!dim_dot(3, 0, 3));
  CHECK(!dim_dot(0, 3, 3));
  CHECK(dim_dot(3, 3, 3));
  int on = 0;
  for (int y = 0; y < 12; ++y)
    for (int x = 0; x < 12; ++x) on += dim_dot(x, y, 3) ? 1 : 0;
  CHECK_EQ(on, 72);
  CHECK(dim_dot(4, 4, 5) && !dim_dot(5, 4, 5));
}

TEST(picker_format_target) {
  CaptureTarget t{CaptureMode::Desktop, {-100, 200, 540, 680}, 0, 1234, {0, 1}};
  CHECK_EQ(format_target(t),
           std::wstring(L"mode=desktop rect=-100,200,540,680 size=640x480 hwnd=0x0 pid=1234 monitors=0,1"));
  CaptureTarget w{CaptureMode::Window, {0, 0, 800, 600}, 0x1A2B, 42, {1}};
  CHECK_EQ(format_target(w), std::wstring(L"mode=window rect=0,0,800,600 size=800x600 hwnd=0x1A2B pid=42 monitors=1"));
}

TEST(picker_tag_row_position) {
  const RectI mon{0, 0, 1920, 1080};
  // Below the selection, right-aligned with its right edge.
  CHECK(tag_row_position({100, 100, 600, 400}, {200, 30}, mon, 12) == PointI{400, 412});
  // No room below: above.
  CHECK(tag_row_position({100, 100, 600, 1070}, {200, 30}, mon, 12) == PointI{400, 58});
  // No room above or below: inside, at the bottom.
  CHECK(tag_row_position({0, 0, 1920, 1080}, {200, 30}, mon, 12) == PointI{1708, 1038});
  // Kept on the monitor horizontally.
  CHECK(tag_row_position({10, 100, 80, 400}, {200, 30}, mon, 12) == PointI{0, 412});
}
TEST(picker_drag_tag_follows_the_dragged_corner) {
  const RectI mon{0, 0, 1920, 1080};
  const RectI sel{100, 100, 600, 400};
  // Bottom-right corner under the pointer: below it, right-aligned with it.
  CHECK(drag_tag_position(sel, {600, 400}, {120, 20}, mon, 12) == PointI{480, 412});
  // Top-left corner: above it, left-aligned with it.
  CHECK(drag_tag_position(sel, {100, 100}, {120, 20}, mon, 12) == PointI{100, 68});
  // Top-right and bottom-left.
  CHECK(drag_tag_position(sel, {600, 100}, {120, 20}, mon, 12) == PointI{480, 68});
  CHECK(drag_tag_position(sel, {100, 400}, {120, 20}, mon, 12) == PointI{100, 412});
  // The pointer near a corner (not exactly on it) picks that corner.
  CHECK(drag_tag_position(sel, {590, 395}, {120, 20}, mon, 12) == PointI{480, 412});
  // No room outside: inside the corner instead; always on the monitor horizontally.
  CHECK(drag_tag_position({0, 0, 1920, 1080}, {1920, 1080}, {120, 20}, mon, 12) == PointI{1800, 1048});
  CHECK(drag_tag_position({0, 0, 1920, 1080}, {0, 0}, {120, 20}, mon, 12) == PointI{0, 12});
  CHECK(drag_tag_position({-50, 100, 40, 300}, {-50, 300}, {120, 20}, mon, 12) == PointI{0, 312});
}
