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

TEST(shot_item_list_shares_items) {
  const ItemList a{line_stroke(0, 3), Shape{}};
  ItemList b = a;  // a copy shares the list and its items
  CHECK(b.same(a));
  CHECK(&b[0] == &a[0]);
  b.push_back(line_stroke(5, 2));  // a change makes a new list; the copy keeps the old one
  CHECK(!b.same(a));
  CHECK_EQ(a.size(), size_t(2));
  CHECK_EQ(b.size(), size_t(3));
  CHECK(&b[0] == &a[0] && &b[1] == &a[1]);  // the items it kept are shared
  CHECK(b.ptr(0) == a.ptr(0));
  const ItemList c{line_stroke(0, 3), Shape{}};  // equal items in a list of its own
  CHECK(c == a && !c.same(a));
  CHECK(!(b == a));
  b.pop_back();
  CHECK(b == a && !b.same(a));
  ItemList none;
  CHECK(none.empty() && none == ItemList{} && none.same(ItemList{}));
  size_t n = 0;
  for (const ShotItem& it : a) n += std::holds_alternative<Stroke>(it) ? 1 : 10;
  CHECK_EQ(n, size_t(11));
}

TEST(shot_item_list_changes_leave_copies_alone) {
  ItemList items{line_stroke(0, 11)};
  begin_erase_mark(items, {50, 0}, 12);
  const ItemList before = items;
  extend_erase_mark(items, {80, 0});  // the mark grows in a new list: the copy still has the one point
  CHECK_EQ(std::get<EraseMark>(before.back()).pts.size(), size_t(1));
  CHECK_EQ(std::get<EraseMark>(items.back()).pts.size(), size_t(2));
  CHECK(&items[0] == &before[0]);
  CHECK(!erase_items_at(items, {500, 500}, 4));  // nothing erased: the same list
  const ItemList kept = items;
  CHECK(erase_items_at(items, {50, 2}, 4));
  CHECK_EQ(kept.size(), size_t(2));
  CHECK_EQ(items.size(), size_t(1));
}

TEST(shot_doc_undo_states_share_items) {
  ShotDoc d;
  d.add(line_stroke(0, 3));
  const ShotItem* first = &d.items()[0];
  d.add(Shape{});
  d.add(line_stroke(5, 2));
  CHECK(&d.items()[0] == first);  // never copied: every undo state shares it
  CHECK(d.undo() && d.undo());
  CHECK(&d.items()[0] == first);
  CHECK(d.redo());
  CHECK(&d.items()[0] == first);
  const ItemList now = d.items();
  CHECK(d.clear());
  CHECK(d.undo());
  CHECK(d.items().same(now));  // undo gives back the very list
}

TEST(shot_doc_eraser_drag_is_one_step) {
  ShotDoc d;
  d.add(line_stroke(0, 11));  // x 0..100
  d.begin_change();
  begin_erase_mark(d.changing(), {50, 0}, 12);
  extend_erase_mark(d.changing(), {80, 0});
  drop_idle_erase_mark(d.changing());
  d.end_change();
  CHECK_EQ(d.items().size(), size_t(2));  // the stroke stays whole; the mark hides its ink under the path
  const auto& m = std::get<EraseMark>(d.items()[1]);
  CHECK(m.size == 12.0f);
  CHECK(m.pts == (std::vector<PointF>{{50, 0}, {80, 0}}));
  CHECK_EQ(std::get<Stroke>(d.items()[0]).pts.size(), size_t(11));
  CHECK(d.undo());
  CHECK_EQ(d.items().size(), size_t(1));
  d.begin_change();  // a drag over nothing adds no step
  begin_erase_mark(d.changing(), {500, 500}, 12);
  extend_erase_mark(d.changing(), {520, 500});
  drop_idle_erase_mark(d.changing());
  d.end_change();
  CHECK_EQ(d.items().size(), size_t(1));
  CHECK(d.undo());  // only the stroke's add is left to undo
  CHECK(!d.can_undo());
}

TEST(shot_erase_mark_touches_along_its_path) {
  Stroke thin;  // a thin vertical line at x 100
  thin.pts = {{100, 0}, {100, 200}};
  thin.size = 2;
  // A fast drag: two samples far either side of the line still crosses it.
  ItemList items{thin};
  begin_erase_mark(items, {0, 100}, 8);
  extend_erase_mark(items, {200, 100});
  CHECK(erase_mark_touches(items, 1));
  drop_idle_erase_mark(items);
  CHECK_EQ(items.size(), size_t(2));
  // Only items before the mark count: a mark over a later stroke touches nothing.
  ItemList later;
  begin_erase_mark(later, {0, 100}, 8);
  later.push_back(thin);
  CHECK(!erase_mark_touches(later, 0));
  // A single click erases a full circle: it touches ink within its radius.
  ItemList click{thin};
  begin_erase_mark(click, {105, 50}, 12);
  CHECK(erase_mark_touches(click, 1));
  ItemList miss{thin};
  begin_erase_mark(miss, {120, 50}, 12);
  drop_idle_erase_mark(miss);
  CHECK_EQ(miss.size(), size_t(1));
}

TEST(shot_erase_mark_kept_over_ink_the_outline_misses) {
  // Ink drawn beyond an item's hit outline still keeps the mark that erased it, so it can't reappear on release.
  auto kept = [](ShotItem item, PointF c, float size) {
    ItemList items{std::move(item)};
    begin_erase_mark(items, c, size);
    drop_idle_erase_mark(items);
    return items.size() == 2;
  };
  Shape arrow{ShapeKind::Arrow, {0, 0}, {100, 0}};
  arrow.thickness = 4;
  CHECK(kept(arrow, {86, 9}, 4));  // inside the filled head, 9 px off the shaft
  Shape open = arrow;
  open.head = ArrowHead::Open;
  CHECK(kept(open, {85, 9.5f}, 4));  // on a barb
  Shape dbl = arrow;
  dbl.kind = ShapeKind::DoubleArrow;
  CHECK(kept(dbl, {14, -9}, 4));  // the head at the start
  Shape rounded{ShapeKind::RoundedRect, {0, 0}, {200, 100}};
  rounded.thickness = 4;
  CHECK(kept(rounded, {7, 7}, 4));  // the middle of a corner arc
  Stroke marker;
  marker.marker = true;
  marker.size = 20;
  marker.pts = {{0, 0}, {100, 0}};
  CHECK(kept(marker, {109, 9}, 2));  // the corner of a square end
  CHECK(!kept(arrow, {50, 40}, 4));  // far from everything: still dropped
}

TEST(shot_erase_marks_keep_shapes_and_text) {
  TextItem t;
  t.pos = {400, 400};
  t.w = 100;
  t.h = 30;
  ItemList items{Shape{ShapeKind::Rectangle, {200, 200}, {300, 300}}, t};
  begin_erase_mark(items, {200, 250}, 10);  // over the rectangle's edge
  extend_erase_mark(items, {450, 415});     // and on through the text
  drop_idle_erase_mark(items);
  CHECK_EQ(items.size(), size_t(3));  // nothing removed: the mark hides only what is under it
  CHECK(std::holds_alternative<Shape>(items[0]) && std::holds_alternative<TextItem>(items[1]));
  CHECK(!item_hit(items[2], {200, 250}, 10));  // a mark has no ink of its own
}

TEST(shot_eraser_whole_items) {
  ItemList items{line_stroke(0, 11), Shape{ShapeKind::Rectangle, {200, 200}, {300, 300}}};
  begin_erase_mark(items, {50, 0}, 8);
  CHECK(erase_items_at(items, {50, 2}, 4));
  CHECK_EQ(items.size(), size_t(2));             // the stroke went whole; the mark stays (it has no ink)
  CHECK(!erase_items_at(items, {250, 250}, 4));  // inside an unfilled rectangle: nothing to erase
  CHECK(erase_items_at(items, {200, 250}, 4));   // on its edge
  CHECK_EQ(items.size(), size_t(1));
  CHECK(std::holds_alternative<EraseMark>(items[0]));
}

TEST(shot_first_mark_after) {
  const Stroke a = line_stroke(0, 2), b = line_stroke(10, 2), c = line_stroke(20, 2);
  const ItemList items{a, EraseMark{{{0, 0}}, 8}, b, EraseMark{{{0, 10}}, 8}, c};
  CHECK(first_mark_after(items) == (std::vector<int>{1, -1, 3, -1, -1}));
  CHECK(first_mark_after({}).empty());
  CHECK(has_ink(items));
  CHECK(!has_ink({EraseMark{{{0, 0}}, 8}}));
  CHECK(!has_ink({}));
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

TEST(first_clear_takes_the_first_option_off_the_obstacles) {
  const RectI screen{0, 0, 1920, 1080};
  const RectI bar{800, 1000, 1200, 1052};
  const RectI over{700, 1010, 1100, 1062}, above{700, 940, 1100, 992}, left{390, 1010, 790, 1062};
  CHECK(first_clear({above, over}, {bar}, screen) == above);
  CHECK(first_clear({over, above}, {bar}, screen) == above);  // the one on the bar is skipped
  CHECK(first_clear({over, {700, 1060, 1100, 1112}, left}, {bar}, screen) == left);  // off the screen: skipped
  CHECK(first_clear({over, above}, {bar, {0, 950, 1920, 960}}, screen) == over);  // none clear: the first
  CHECK(first_clear({over}, {RectI{0, 0, 0, 0}}, screen) == over);  // an empty rect avoids nothing
  CHECK(first_clear({{800, 948, 1200, 1000}}, {bar}, screen) == (RectI{800, 948, 1200, 1000}));  // touching is clear
}

TEST(shot_doc_clear) {
  ShotDoc d;
  CHECK(!d.clear());
  CHECK(!d.can_undo());
  d.add(line_stroke(0, 3));
  d.add(line_stroke(5, 3));
  CHECK(d.clear());
  CHECK(d.items().empty());
  CHECK(d.undo());
  CHECK_EQ(d.items().size(), size_t(2));
  CHECK(d.redo());
  CHECK(d.items().empty());
  CHECK(!d.clear());
}

TEST(shot_toolbar_beside_before_inside) {
  const RectI screen{0, 0, 1920, 1080};
  // Full height, room on the right: beside it, bottom-aligned, not inside it.
  RectI sel{100, 0, 900, 1080};
  RectI t = place_toolbar(sel, screen, 300, 40, 8);
  CHECK(t.l >= sel.r + 8 && t.r <= 1912 && t.b <= 1072 && t.t >= 8);
  // Room only on the left.
  sel = {1000, 0, 1920, 1080};
  t = place_toolbar(sel, screen, 300, 40, 8);
  CHECK(t.r <= sel.l - 8 && t.l >= 8);
  // Neither above, below nor beside: inside the bottom-right corner, as before.
  t = place_toolbar({200, 0, 1800, 1080}, screen, 300, 40, 8);
  CHECK(t.r == 1792 && t.b == 1072);
}

TEST(shot_live_toolbar_dodges_rec_bar_off_the_area) {
  const RectI screen{0, 0, 1920, 1080};
  // Recorded area with 60 px under it; the REC bar sits there, so the toolbar can't go under the area.
  const RectI area{0, 0, 1920, 1020};
  const RectI rec{760, 1030, 1160, 1070};
  const RectI t{760, 1028, 1160, 1068};  // where place_toolbar put it: on the bar
  const RectI moved = dodge_rec_bar(t, rec, area, screen, 8);
  const bool on_area = moved.l < area.r && area.l < moved.r && moved.t < area.b && area.t < moved.b;
  const bool on_bar = moved.l < rec.r && rec.l < moved.r && moved.t < rec.b && rec.t < moved.b;
  CHECK(!on_bar);
  CHECK(!on_area);  // beside the bar, not up into the recording
  CHECK(moved.l >= 0 && moved.r <= 1920 && moved.t >= 0 && moved.b <= 1080);
  // Full-screen recording: nowhere off the area, so just off the bar.
  const RectI full = dodge_rec_bar({760, 1000, 1160, 1040}, {760, 1020, 1160, 1060}, screen, screen, 8);
  CHECK(!(full.l < 1160 && 760 < full.r && full.t < 1060 && 1020 < full.b));
}
