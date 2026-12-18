#include "check.h"
#include "core/selection.h"

using namespace javil;

static const std::vector<MonitorInfo> mons{{{0, 0, 2560, 1440}, 1, 270, false},
                                           {{-1920, 180, 0, 1260}, 2, 60, false}};

TEST(region_clamps_to_start_monitor) {
  CHECK(region_for_drag({100, 100}, {-500, 50}, CaptureMode::Region, mons) == RectI{0, 50, 100, 100});
}
TEST(region_desktop_negative_coords) {
  auto r = region_for_drag({-100, 200}, {100, 300}, CaptureMode::Desktop, mons);
  CHECK(r == RectI{-100, 200, 100, 300});
  CHECK(monitors_touching(r, mons).size() == 2);
  CHECK(desktop_bounds(mons) == RectI{-1920, 0, 2560, 1440});
  CHECK(monitor_at({-5, 500}, mons) == size_t(1));
}
TEST(normalize_and_even) {
  CHECK(normalize({10, 10}, {5, 20}) == RectI{5, 10, 10, 20});
  CHECK(even_rect({0, 0, 601, 401}) == RectI{0, 0, 600, 400});
}
TEST(usable_region_minimum) {
  CHECK(!is_usable_region({0, 0, 63, 64}));
  CHECK(!is_usable_region({0, 0, 10, 10}));
  CHECK(is_usable_region({0, 0, 64, 64}));
}
TEST(pick_window_skips_own_cloaked_minimized) {
  std::vector<WindowInfo> z{{1, {0, 0, 2560, 1440}, true, false, false, true, 1, L"overlay"},
                            {2, {0, 0, 800, 600}, true, true, false, false, 2, L"cloaked"},
                            {3, {0, 0, 800, 600}, true, false, true, false, 3, L"min"},
                            {4, {0, 0, 800, 600}, true, false, false, false, 4, L"A"},
                            {5, {0, 0, 900, 700}, true, false, false, false, 5, L"B"}};
  CHECK(pick_window({10, 10}, z) == size_t(3));
  CHECK(pick_window({850, 650}, z) == size_t(4));
  CHECK(!pick_window({2000, 1000}, z));
}
TEST(control_bar_placement) {
  RectI mon{0, 0, 2560, 1440};
  Size bar{300, 36};
  CHECK(control_bar_position({100, 100, 900, 700}, bar, mon, 8) == PointI{350, 708});
  CHECK(control_bar_position({100, 500, 900, 1420}, bar, mon, 8) == PointI{350, 456});
  CHECK(control_bar_position({0, 0, 2560, 1420}, bar, mon, 8) == PointI{1130, 1376});
}
TEST(control_bar_inside_fallback_stays_on_monitor) {
  // A desktop region taller than this monitor: the inside-bottom fallback is clamped to [mon.t, mon.b - bar.h].
  RectI mon{0, 0, 2560, 1440};
  Size bar{300, 36};
  CHECK(control_bar_position({0, -500, 2560, 2000}, bar, mon, 8) == PointI{1130, 1404});
  CHECK(control_bar_position({0, -900, 2560, -20}, bar, mon, 8) == PointI{1130, 0});  // far above it
}
TEST(region_start_off_monitor_uses_nearest) {
  // start in the dead area left of/above monitor 2's top (y<180), nearest is monitor 2
  auto r = region_for_drag({-100, 100}, {-50, 300}, CaptureMode::Region, mons);
  CHECK(r == RectI{-100, 180, -50, 300});
}
TEST(rect_helpers) {
  const RectI a{0, 0, 10, 10}, b{5, -5, 20, 6};
  CHECK(contains(a, {0, 0}) && contains(a, {9, 9}) && !contains(a, {10, 5}) && !contains(a, {5, -1}));
  CHECK(intersect(a, b) == RectI{5, 0, 10, 6});
  CHECK(unite(a, b) == RectI{0, -5, 20, 10});
}

TEST(primary_monitor_is_at_origin) {
  const std::vector<MonitorInfo> two{{{100, 0, 1100, 800}, 1, 60, false}, {{0, 0, 100, 800}, 2, 60, false}};
  CHECK(primary_monitor(two) == size_t(1));
  CHECK(!primary_monitor(std::vector<MonitorInfo>{}).has_value());
  const std::vector<MonitorInfo> none{{{100, 0, 1100, 800}, 1, 60, false}, {{-500, 10, 0, 800}, 2, 60, false}};
  CHECK(!primary_monitor(none).has_value());
}
