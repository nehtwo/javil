#include <cmath>

#include "check.h"
#include "core/annotator.h"

using namespace javil;

namespace {

void fake_measure(TextItem& t) {
  t.w = 10.0f * float(t.text.size());
  t.h = 20;
}

template <class T>
const T* last_as(const ShotDoc& d) {
  return d.items().empty() ? nullptr : std::get_if<T>(&d.items().back());
}

}  // namespace

TEST(annotator_draw_stroke) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  CHECK(a.press({0, 0}));
  CHECK(a.busy());
  a.move({50, 0}, false);
  a.release({100, 0});
  CHECK(!a.busy());
  CHECK_EQ(a.doc().items().size(), size_t(1));
  const Stroke* s = last_as<Stroke>(a.doc());
  CHECK(s != nullptr);
  CHECK(s->pts.front() == (PointF{0, 0}));
  CHECK(s->pts.back() == (PointF{100, 0}));
  CHECK(s->brush == set.draw.brush);
  CHECK_EQ(s->size, set.draw.size);
  CHECK(s->colour == set.draw.colour);
  CHECK_EQ(s->opacity, set.draw.opacity);
}

TEST(annotator_marker_kinds) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Marker);
  set.marker.type = MarkerType::Highlighter;
  a.press({0, 0});
  a.release({40, 0});
  const Stroke* s = last_as<Stroke>(a.doc());
  CHECK(s && s->highlighter && !s->marker);
  set.marker.type = MarkerType::Marker;
  a.press({0, 10});
  a.release({40, 10});
  s = last_as<Stroke>(a.doc());
  CHECK(s && s->marker && !s->highlighter);
  CHECK_EQ(a.doc().items().size(), size_t(2));
}

TEST(annotator_shape_snaps_and_drops_tiny) {
  ShotSettings set;
  set.shape.kind = ShapeKind::Line;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Shape);
  a.press({0, 0});
  a.move({100, 10}, true);
  const auto live = a.live();
  CHECK(live.has_value());
  const Shape* sh = std::get_if<Shape>(&*live);
  CHECK(sh != nullptr);
  CHECK(sh->b == constrain_shape(ShapeKind::Line, {0, 0}, {100, 10}));
  a.release({100, 10});
  CHECK_EQ(a.doc().items().size(), size_t(1));
  CHECK(!a.live().has_value());
  a.press({5, 5});
  a.move({6, 6}, false);
  a.release({6, 6});
  CHECK_EQ(a.doc().items().size(), size_t(1));
  CHECK(!a.busy());
}

TEST(annotator_text_typing) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Text);
  CHECK(a.press({10, 100}));
  CHECK(a.typing());
  auto live = a.live();
  CHECK(live.has_value());
  const TextItem* t = std::get_if<TextItem>(&*live);
  CHECK(t != nullptr);
  CHECK_EQ(t->pos.x, 10.0f);
  CHECK_EQ(t->pos.y, 100.0f - 28 * 0.6f);
  CHECK(a.type(L'a'));
  CHECK(a.type(L'\r'));
  CHECK(a.type(L'b'));
  CHECK(a.type(L'\b'));
  CHECK(!a.type(L'\x01'));
  live = a.live();
  CHECK(std::get_if<TextItem>(&*live)->text == L"a\n");
  CHECK(a.paste(L"x\r\ny"));
  live = a.live();
  CHECK(std::get_if<TextItem>(&*live)->text == L"a\nx\ny");
  CHECK(a.type(L'\b'));
  CHECK(a.type(L'\b'));
  CHECK(a.type(L'\b'));
  CHECK(a.commit_text());
  CHECK(!a.typing());
  CHECK_EQ(a.doc().items().size(), size_t(1));
  const TextItem* c = last_as<TextItem>(a.doc());
  CHECK(c != nullptr);
  CHECK_EQ(c->w, 10.0f * float(c->text.size()));
  CHECK_EQ(c->h, 20.0f);
  CHECK(!a.type(L'z'));
  CHECK(!a.paste(L"z"));
}

TEST(annotator_text_undo_drops) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Text);
  a.press({10, 100});
  a.type(L'a');
  a.type(L'b');
  CHECK(a.undo());
  CHECK(!a.typing());
  CHECK(a.doc().items().empty());
  CHECK(!a.live().has_value());
}

TEST(annotator_eraser_parts_and_whole) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  a.press({0, 0});
  a.move({50, 0}, false);
  a.release({100, 0});
  a.set_tool(ShotTool::Eraser);
  set.eraser.whole = false;
  a.press({20, 0});
  a.move({60, 0}, false);
  a.release({60, 0});
  CHECK_EQ(a.doc().items().size(), size_t(2));
  CHECK(std::holds_alternative<EraseMark>(a.doc().items().back()));
  CHECK(a.doc().can_undo());
  CHECK(a.undo());
  CHECK_EQ(a.doc().items().size(), size_t(1));
  a.press({20, 500});  // over nothing
  a.move({60, 500}, false);
  a.release({60, 500});
  CHECK_EQ(a.doc().items().size(), size_t(1));
  set.eraser.whole = true;
  a.press({20, 0});
  a.move({60, 0}, false);
  a.release({60, 0});
  CHECK(a.doc().items().empty());
}

TEST(annotator_clear) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  for (float y : {0.0f, 30.0f}) {
    a.press({0, y});
    a.release({50, y});
  }
  CHECK_EQ(a.doc().items().size(), size_t(2));
  CHECK(a.clear());
  CHECK(a.doc().items().empty());
  CHECK(a.undo());
  CHECK_EQ(a.doc().items().size(), size_t(2));
  CHECK(a.clear());
  CHECK(a.redo() == false);
  ShotSettings set2;
  Annotator b(set2, fake_measure);
  CHECK(!b.clear());
  CHECK(!b.doc().can_undo());
}

TEST(annotator_version_bumps) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  uint64_t v = a.version();
  a.move({10, 10}, false);  // nothing under way
  CHECK_EQ(a.version(), v);
  a.press({0, 0});
  CHECK(a.version() != v);
  v = a.version();
  a.move({50, 0}, false);
  CHECK(a.version() != v);
  v = a.version();
  a.release({100, 0});
  CHECK(a.version() != v);
  v = a.version();
  CHECK(a.undo());
  CHECK(a.version() != v);
  v = a.version();
  CHECK(!a.undo());
  CHECK_EQ(a.version(), v);
  a.redo();
  v = a.version();
  a.set_tool(ShotTool::Text);
  a.press({10, 100});
  v = a.version();
  a.type(L'a');
  CHECK(a.version() != v);
  v = a.version();
  a.commit_text();
  CHECK(a.version() != v);
  v = a.version();
  CHECK(a.clear());
  CHECK(a.version() != v);
  v = a.version();
  CHECK(!a.clear());
  CHECK_EQ(a.version(), v);
}

TEST(annotator_snapshot) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  a.press({0, 0});
  a.release({50, 0});
  a.press({0, 20});
  a.move({40, 20}, false);
  const MarksSnapshot snap = a.snapshot();
  CHECK_EQ(snap.items.size(), size_t(1));
  CHECK(snap.live.has_value());
  CHECK(std::holds_alternative<Stroke>(*snap.live));
}

TEST(annotator_snapshot_items_compare) {  // the recorder re-renders the committed items only when they differ
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  a.press({0, 0});
  a.release({50, 0});
  a.press({0, 20});
  a.move({40, 20}, false);
  const MarksSnapshot before = a.snapshot();
  a.move({80, 30}, false);  // only the live stroke moves
  const MarksSnapshot moved = a.snapshot();
  CHECK(moved.items == before.items);
  CHECK(!(*moved.live == *before.live));
  a.release({90, 30});
  CHECK(!(a.snapshot().items == before.items));
  a.undo();
  CHECK(a.snapshot().items == before.items);
  CHECK(a.snapshot().items.same(before.items));  // the very list: the recorder compares it in O(1)
  CHECK(a.snapshot().items.same(a.doc().items()));
}

TEST(annotator_caret_reset) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Text);
  a.press({0, 50});
  CHECK(a.caret_reset());
  CHECK(!a.caret_reset());
  a.type(L'a');
  CHECK(a.caret_reset());
  CHECK(!a.caret_reset());
}

TEST(annotator_press_while_busy_ends_the_drag) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Draw);
  CHECK(a.press({0, 0}));
  a.move({50, 0}, false);
  CHECK(a.press({0, 40}));  // the first drag never got its release
  CHECK(a.busy());
  CHECK_EQ(a.doc().items().size(), size_t(1));
  const Stroke* first = last_as<Stroke>(a.doc());
  CHECK(first != nullptr);
  CHECK(first->pts.back() == (PointF{0, 40}));  // ended as release at the new press point would
  a.release({30, 40});
  CHECK(!a.busy());
  CHECK_EQ(a.doc().items().size(), size_t(2));
}

TEST(annotator_typing_edges) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  a.set_tool(ShotTool::Text);
  a.press({10, 100});
  CHECK(a.caret_reset());
  const uint64_t v = a.version();
  CHECK(a.type(L'\b'));  // nothing to delete: still a keystroke
  CHECK(a.caret_reset());
  CHECK_EQ(a.version(), v);
  a.type(L'a');
  CHECK(a.drop_text());
  CHECK(!a.typing());
  CHECK(a.doc().items().empty());
  CHECK(!a.drop_text());
}

TEST(annotator_commits_text_first) {
  ShotSettings set;
  {
    Annotator a(set, fake_measure);
    a.set_tool(ShotTool::Text);
    a.press({10, 100});
    a.type(L'a');
    a.set_tool(ShotTool::Draw);
    CHECK(!a.typing());
    CHECK_EQ(a.doc().items().size(), size_t(1));
  }
  {
    Annotator a(set, fake_measure);
    a.set_tool(ShotTool::Text);
    a.press({10, 100});
    a.type(L'a');
    CHECK(a.redo());
    CHECK(!a.typing());
    CHECK_EQ(a.doc().items().size(), size_t(1));
  }
  {
    Annotator a(set, fake_measure);
    a.set_tool(ShotTool::Text);
    a.press({10, 100});
    a.type(L'a');
    CHECK(a.clear());
    CHECK(!a.typing());
    CHECK(a.doc().items().empty());
    CHECK(a.undo());  // the committed text, then cleared, comes back
    CHECK_EQ(a.doc().items().size(), size_t(1));
  }
}

TEST(annotator_add) {
  ShotSettings set;
  Annotator a(set, fake_measure);
  const uint64_t v = a.version();
  Shape sh;
  sh.a = {0, 0};
  sh.b = {20, 20};
  a.add(sh);
  CHECK(a.version() != v);
  CHECK_EQ(a.doc().items().size(), size_t(1));
  CHECK(a.undo());
  CHECK(a.doc().items().empty());
}

// ---- marks_changed: where the on-screen marks layer must be redrawn between two snapshots ------------------------

namespace {

bool covers(RectI r, float x, float y) { return x >= float(r.l) && x < float(r.r) && y >= float(r.t) && y < float(r.b); }
bool empty_rect(RectI r) { return r.w() <= 0 || r.h() <= 0; }

Stroke line_stroke(int n, float size = 4) {  // n points along y = 100, 20 px apart from x = 100
  Stroke s;
  s.size = size;
  for (int i = 0; i < n; ++i) s.pts.push_back({100.0f + 20.0f * float(i), 100.0f});
  return s;
}

}  // namespace

TEST(marks_changed_nothing) {
  MarksSnapshot a;
  a.items.push_back(line_stroke(5));
  a.live = Shape{};
  CHECK(empty_rect(marks_changed(a, a)));
  CHECK(empty_rect(marks_changed(MarksSnapshot{}, MarksSnapshot{})));
}
TEST(marks_changed_stroke_tail_only) {  // a long stroke growing by a point: only its end is redrawn
  MarksSnapshot a, b;
  a.live = line_stroke(50);
  b.live = line_stroke(51);
  const RectI r = marks_changed(a, b);
  CHECK(covers(r, 100 + 20 * 50, 100));      // the new point
  CHECK(covers(r, 100 + 20 * 49 + 4, 102));  // around the old end (its cap goes)
  CHECK(!covers(r, 100, 100));               // not the start
  CHECK(r.w() < 200);
}
TEST(marks_changed_stroke_committed) {  // the live stroke becoming an item looks the same: nothing (or its tail)
  MarksSnapshot a, b;
  a.items.push_back(Shape{});
  a.live = line_stroke(50);
  b.items = a.items;
  b.items.push_back(line_stroke(50));
  CHECK(empty_rect(marks_changed(a, b)));
  b.items.replace_back(line_stroke(51));  // release added the pointer's last place
  const RectI r = marks_changed(a, b);
  CHECK(covers(r, 100 + 20 * 50, 100));
  CHECK(!covers(r, 100, 100));
}
TEST(marks_changed_shape_old_and_new) {
  Shape s;
  s.kind = ShapeKind::Rectangle;
  s.thickness = 4;
  s.a = {10, 10};
  s.b = {50, 50};
  MarksSnapshot a, b;
  a.live = s;
  s.b = {300, 200};
  b.live = s;
  const RectI r = marks_changed(a, b);
  CHECK(covers(r, 10, 10) && covers(r, 50, 50) && covers(r, 300, 200) && covers(r, 8, 8) && covers(r, 302, 202));
  CHECK(!covers(r, 400, 400));
}
TEST(marks_changed_arrow_head_inside) {  // the head reaches past the box of a and b
  Shape s;
  s.kind = ShapeKind::Arrow;
  s.thickness = 10;
  s.a = {100, 100};
  s.b = {300, 100};
  MarksSnapshot a, b;
  b.items.push_back(s);
  const RectI r = marks_changed(a, b);
  CHECK(covers(r, 270, 100 - 26) && covers(r, 270, 100 + 25));
}
TEST(marks_changed_undo_and_clear) {
  MarksSnapshot a, b;
  Stroke low = line_stroke(2);
  for (PointF& p : low.pts) p.y += 500;
  a.items = {line_stroke(3), low};
  b.items = {line_stroke(3)};
  RectI r = marks_changed(a, b);  // undo of the last one: only it
  CHECK(covers(r, 110, 600) && !covers(r, 100, 100));
  r = marks_changed(a, MarksSnapshot{});  // clear: all of them
  CHECK(covers(r, 110, 600) && covers(r, 100, 100));
}
TEST(marks_changed_erase_mark_tail) {  // an eraser drag growing: only its end
  EraseMark m;
  m.size = 20;
  for (int i = 0; i < 40; ++i) m.pts.push_back({100.0f + 10.0f * float(i), 300.0f});
  MarksSnapshot a, b;
  a.items = {line_stroke(30), m};
  m.pts.push_back({100 + 10 * 40, 300});
  b.items = {line_stroke(30), m};
  const RectI r = marks_changed(a, b);
  CHECK(covers(r, 100 + 10 * 40 + 9, 300));
  CHECK(!covers(r, 100, 300));
}
TEST(marks_changed_text) {
  TextItem t;
  t.pos = {200, 100};
  t.text = L"hi";
  t.size = 20;
  t.w = 40;
  t.h = 30;
  MarksSnapshot a, b;
  b.live = t;
  RectI r = marks_changed(a, b);
  CHECK(covers(r, 200, 100) && covers(r, 239, 129));
  t.w = t.h = 0;  // not measured: still covers a guess of its size
  b.live = t;
  r = marks_changed(a, b);
  CHECK(covers(r, 200, 100) && covers(r, 230, 120));
}
