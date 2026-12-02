#include <cmath>

#include "check.h"
#include "core/shot_model.h"

using namespace javil;

namespace {

Stroke line_stroke(float y, int n) {
  Stroke s;
  for (int i = 0; i < n; ++i) s.pts.push_back({float(i * 10), y});
  s.size = 4;
  return s;
}

}  // namespace

TEST(shot_doc_undo_redo) {
  ShotDoc d;
  CHECK(!d.can_undo());
  d.add(line_stroke(0, 3));
  d.add(Shape{});
  CHECK_EQ(d.items().size(), size_t(2));
  CHECK(d.undo());
  CHECK_EQ(d.items().size(), size_t(1));
  CHECK(d.redo());
  CHECK_EQ(d.items().size(), size_t(2));
  CHECK(d.undo() && d.undo());
  CHECK(d.items().empty());
  CHECK(!d.undo());
  d.add(line_stroke(5, 2));  // a new change drops the redo history
  CHECK(!d.can_redo());
}

TEST(shot_doc_eraser_drag_is_one_step) {
  ShotDoc d;
  d.add(line_stroke(0, 11));  // x 0..100
  d.begin_change();
  CHECK(erase_at(d.changing(), {50, 0}, 6, false));
  CHECK(erase_at(d.changing(), {80, 0}, 6, false));
  d.end_change();
  CHECK_EQ(d.items().size(), size_t(3));  // cut twice: three pieces
  CHECK(d.undo());
  CHECK_EQ(d.items().size(), size_t(1));
  CHECK_EQ(std::get<Stroke>(d.items()[0]).pts.size(), size_t(11));
  d.begin_change();  // a drag over nothing adds no step
  CHECK(!erase_at(d.changing(), {500, 500}, 6, false));
  d.end_change();
  CHECK(d.undo());  // only the stroke's add is left to undo
  CHECK(!d.can_undo());
}

TEST(shot_eraser_whole_and_shapes) {
  std::vector<ShotItem> items{line_stroke(0, 11), Shape{ShapeKind::Rectangle, {200, 200}, {300, 300}}};
  CHECK(erase_at(items, {50, 2}, 4, true));
  CHECK_EQ(items.size(), size_t(1));          // the stroke went whole
  CHECK(!erase_at(items, {250, 250}, 4, false));  // inside an unfilled rectangle: nothing to erase
  CHECK(erase_at(items, {200, 250}, 4, false));   // on its edge
  CHECK(items.empty());
}

TEST(shot_text_hit_uses_its_measured_box) {
  TextItem t;
  t.pos = {10, 10};
  t.w = 100;
  t.h = 30;
  CHECK(item_hit(t, {60, 25}, 1));
  CHECK(!item_hit(t, {200, 25}, 1));
}

TEST(shot_smoothing) {
  const PointF last{0, 0}, raw{100, 0};
  CHECK(smooth_point(last, raw, 0.0f) == raw);
  CHECK(smooth_point(last, raw, 1.0f).x < 20.0f);
  CHECK(smooth_point(last, raw, 0.5f).x > smooth_point(last, raw, 1.0f).x);
  CHECK(far_enough({0, 0}, {3, 4}, 5) && !far_enough({0, 0}, {3, 3}, 5));
}

TEST(shot_curve_passes_through_points) {
  const std::vector<PointF> p{{0, 0}, {10, 10}, {20, 0}, {30, 10}};
  const auto c = smooth_curve(p);
  CHECK_EQ(c.size(), size_t(3));
  CHECK(c[0].p0 == p[0] && c[0].p1 == p[1] && c[2].p1 == p[3]);
  CHECK(smooth_curve({{1, 1}}).empty());
}

TEST(shot_calligraphy_width_follows_direction) {
  // Along the nib (up-right) the stroke is thin; across it (down-right) it is full width.
  const auto along = calligraphy_outline({{0, 0}, {10, -10}, {20, -20}}, 20);
  const auto across = calligraphy_outline({{0, 0}, {10, 10}, {20, 20}}, 20);
  auto width = [](const std::vector<PointF>& o) {
    const PointF a = o[1], b = o[o.size() - 2];
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
  };
  CHECK(width(along) < 7.0f);
  CHECK(width(across) > 18.0f);
}

TEST(shot_arrow_head_points_at_the_tip) {
  const auto f = arrow_head({0, 0}, {100, 0}, 4, ArrowHead::Filled);
  CHECK_EQ(f.size(), size_t(3));
  CHECK(f[0] == (PointF{100, 0}));
  CHECK(f[1].x < 100 && f[2].x < 100 && f[1].y == -f[2].y);
  const auto o = arrow_head({0, 0}, {100, 0}, 4, ArrowHead::Open);
  CHECK(o[1] == (PointF{100, 0}));  // barbs either side of the tip
  CHECK(shaft_end({0, 0}, {100, 0}, 4, ArrowHead::Filled).x < 100.0f);
  CHECK(shaft_end({0, 0}, {100, 0}, 4, ArrowHead::Open).x == 100.0f);
}

TEST(shot_shapes_and_constraints) {
  CHECK_EQ(shape_polygon(ShapeKind::Triangle, {0, 0}, {10, 10}).size(), size_t(3));
  CHECK_EQ(shape_polygon(ShapeKind::Diamond, {0, 0}, {10, 10}).size(), size_t(4));
  CHECK_EQ(shape_polygon(ShapeKind::Star, {0, 0}, {10, 10}).size(), size_t(10));
  CHECK(shape_polygon(ShapeKind::Rectangle, {0, 0}, {10, 10}).empty());
  const PointF sq = constrain_shape(ShapeKind::Rectangle, {0, 0}, {30, -10});
  CHECK(sq.x == 30 && sq.y == -30);
  const PointF ln = constrain_shape(ShapeKind::Line, {0, 0}, {100, 8});
  CHECK(std::abs(ln.y) < 0.01f && std::abs(ln.x - std::sqrt(100.0f * 100 + 64)) < 0.01f);
  CHECK(dash_pattern(LineStyle::Solid).empty());
  CHECK_EQ(dash_pattern(LineStyle::DashDot).size(), size_t(4));
}

TEST(shot_gif_timeline_opposite_the_toolbar) {
  const RectI screen{0, 0, 1920, 1080};
  // Toolbar under the selection: the timeline goes above it.
  RectI sel{400, 300, 1400, 800};
  RectI bar = place_toolbar(sel, screen, 540, 48, 10);
  CHECK(bar.t >= sel.b);
  RectI tl = place_timeline(sel, screen, bar, 540, 48, 10);
  CHECK(tl.b <= sel.t);
  CHECK_EQ(tl.l, bar.l);
  // Selection touching the top: no room above, so inside the selection's top edge.
  sel = {400, 0, 1400, 800};
  bar = place_toolbar(sel, screen, 540, 48, 10);
  tl = place_timeline(sel, screen, bar, 540, 48, 10);
  CHECK(tl.t >= sel.t && tl.b <= sel.b);
  // Toolbar above (no room under): the timeline goes under, or inside the bottom edge.
  sel = {400, 300, 1400, 1080};
  bar = place_toolbar(sel, screen, 540, 48, 10);
  CHECK(bar.b <= sel.t);
  tl = place_timeline(sel, screen, bar, 540, 48, 10);
  CHECK(tl.b <= screen.b && tl.t >= sel.t);
  CHECK(tl.t >= bar.b);
}

TEST(shot_toolbar_under_above_or_inside) {
  const RectI screen{0, 0, 1920, 1080};
  RectI t = place_toolbar({100, 100, 500, 400}, screen, 300, 40, 8);
  CHECK(t.t == 408 && t.l == 150);  // under, centred
  t = place_toolbar({100, 900, 500, 1060}, screen, 300, 40, 8);
  CHECK(t.b == 892);  // no room under: above
  t = place_toolbar(screen, screen, 300, 40, 8);
  CHECK(t.r == 1912 && t.b == 1072);  // full screen: inside the bottom-right corner
  t = place_toolbar({1800, 100, 1900, 200}, screen, 300, 40, 8);
  CHECK(t.r <= 1912);  // kept on the screen
  const RectI m = place_menu({1700, 1000, 1900, 1040}, screen, 320, 200, 8);
  CHECK(m.b <= 1000 - 8 + 1 && m.r <= 1912);  // no room below: above, moved in
}
