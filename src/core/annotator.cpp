#include "core/annotator.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace javil {

Annotator::Annotator(ShotSettings& set, std::function<void(TextItem&)> measure)
    : set_(set), measure_(std::move(measure)) {}

void Annotator::set_tool(ShotTool t) {
  commit_text();
  tool_ = t;
}

bool Annotator::press(PointF p) {
  if (busy()) release(p);  // a drag that never saw its button-up ends here
  switch (tool_) {
    case ShotTool::Draw:
    case ShotTool::Marker: {
      Stroke st;
      st.pts = {p};
      if (tool_ == ShotTool::Draw) {
        st.brush = set_.draw.brush;
        st.size = set_.draw.size;
        st.colour = set_.draw.colour;
        st.opacity = set_.draw.opacity;
      } else {
        st.marker = set_.marker.type == MarkerType::Marker;
        st.highlighter = !st.marker;
        st.size = set_.marker.size;
        st.colour = set_.marker.colour;
        st.opacity = set_.marker.opacity;
      }
      live_stroke_ = st;
      last_ = p;
      drawing_ = true;
      break;
    }
    case ShotTool::Shape: {
      Shape sh;
      sh.kind = set_.shape.kind;
      sh.line = set_.shape.line;
      sh.head = set_.shape.head;
      sh.thickness = set_.shape.thickness;
      sh.colour = set_.shape.colour;
      sh.opacity = set_.shape.opacity;
      sh.filled = set_.shape.filled;
      sh.a = sh.b = p;
      live_shape_ = sh;
      shaping_ = true;
      break;
    }
    case ShotTool::Eraser:
      doc_.begin_change();
      if (set_.eraser.whole) erase_items_at(doc_.changing(), p, set_.eraser.size / 2);
      else begin_erase_mark(doc_.changing(), p, set_.eraser.size);
      erasing_ = true;
      break;
    case ShotTool::Text:
      commit_text();
      live_text_ = TextItem{};
      live_text_.pos = {p.x, p.y - set_.text.size * 0.6f};  // the click is about the middle of the first line
      typing_ = true;
      sync_text_style();
      caret_reset_ = true;
      break;
    default: return false;
  }
  bump();
  return true;
}

bool Annotator::move(PointF p, bool shift) {
  if (drawing_) {
    const float smooth = tool_ == ShotTool::Draw ? set_.draw.smooth : 0.3f;
    const PointF sm = smooth_point(last_, p, smooth);
    const bool kept = far_enough(live_stroke_.pts.back(), sm, std::max(1.5f, live_stroke_.size * 0.12f));
    if (kept) live_stroke_.pts.push_back(sm);
    last_ = sm;
    if (kept) bump();
    return kept;
  }
  if (shaping_) {
    const PointF b = shift ? constrain_shape(live_shape_.kind, live_shape_.a, p) : p;
    if (b == live_shape_.b) return false;
    live_shape_.b = b;
    bump();
    return true;
  }
  if (erasing_) {
    if (set_.eraser.whole) erase_items_at(doc_.changing(), p, set_.eraser.size / 2);
    else extend_erase_mark(doc_.changing(), p);
    bump();
    return true;
  }
  return false;
}

bool Annotator::release(PointF p) {
  if (drawing_) {
    drawing_ = false;
    if (far_enough(live_stroke_.pts.back(), p, 1.0f)) live_stroke_.pts.push_back(p);  // reach the pointer
    doc_.add(live_stroke_);
  } else if (shaping_) {
    shaping_ = false;
    const PointF d{live_shape_.b.x - live_shape_.a.x, live_shape_.b.y - live_shape_.a.y};
    if (std::abs(d.x) + std::abs(d.y) > 3) doc_.add(live_shape_);
  } else if (erasing_) {
    erasing_ = false;
    if (!set_.eraser.whole) drop_idle_erase_mark(doc_.changing());
    doc_.end_change();
  } else {
    return false;
  }
  bump();
  return true;
}

bool Annotator::type(wchar_t c) {
  if (!typing_) return false;
  bool changed = true;
  if (c == L'\b') {
    changed = !live_text_.text.empty();
    if (changed) live_text_.text.pop_back();
  } else if (c == L'\r') {
    live_text_.text += L'\n';
  } else if (c >= 32) {
    live_text_.text += c;
  } else {
    return false;
  }
  caret_reset_ = true;
  if (changed) bump();
  return true;
}

bool Annotator::paste(std::wstring_view text) {
  if (!typing_) return false;
  for (wchar_t c : text)
    if (c != L'\r') live_text_.text += c;
  caret_reset_ = true;
  bump();
  return true;
}

bool Annotator::commit_text() {
  if (!typing_) return false;
  typing_ = false;
  if (!live_text_.text.empty()) {
    measure_(live_text_);
    doc_.add(live_text_);
  }
  bump();
  return true;
}

bool Annotator::drop_text() {
  if (!typing_) return false;
  typing_ = false;
  bump();
  return true;
}

bool Annotator::undo() {
  if (typing_) return drop_text();  // undo while typing drops the text being typed
  if (!doc_.undo()) return false;
  bump();
  return true;
}

bool Annotator::redo() {
  const bool committed = commit_text();
  const bool redone = doc_.redo();
  if (redone) bump();
  return committed || redone;
}

bool Annotator::clear() {
  const bool committed = commit_text();
  const bool cleared = doc_.clear();
  if (cleared) bump();
  return committed || cleared;
}

void Annotator::add(ShotItem item) {
  doc_.add(std::move(item));
  bump();
}

void Annotator::sync_text_style() {
  if (!typing_) return;
  live_text_.font = set_.text.font;
  live_text_.size = set_.text.size;
  live_text_.colour = set_.text.colour;
  live_text_.opacity = set_.text.opacity;
  live_text_.bold = set_.text.bold;
  live_text_.italic = set_.text.italic;
  bump();
}

std::optional<ShotItem> Annotator::live() const {
  if (drawing_) return ShotItem{live_stroke_};
  if (shaping_) return ShotItem{live_shape_};
  if (typing_) return ShotItem{live_text_};
  return std::nullopt;
}

MarksSnapshot Annotator::snapshot() const { return {doc_.items(), live()}; }

bool Annotator::caret_reset() { return std::exchange(caret_reset_, false); }

namespace {

// A float box grown point by point; empty until the first point.
struct Box {
  float l = 0, t = 0, r = 0, b = 0;
  bool any = false;
  void add(PointF p, float pad) {
    if (!any) {
      l = p.x - pad, t = p.y - pad, r = p.x + pad, b = p.y + pad;
      any = true;
      return;
    }
    l = std::min(l, p.x - pad), t = std::min(t, p.y - pad), r = std::max(r, p.x + pad), b = std::max(b, p.y + pad);
  }
  void add(const Box& o) {
    if (!o.any) return;
    add({o.l, o.t}, 0);
    add({o.r, o.b}, 0);
  }
  RectI rect() const {
    if (!any) return {0, 0, 0, 0};
    return {int(std::floor(l)) - 1, int(std::floor(t)) - 1, int(std::ceil(r)) + 1, int(std::ceil(b)) + 1};
  }
};

// Points from `from` on, padded for a line `width` wide through them. Catmull-Rom curves bulge past their points by
// up to a fraction of a segment, so the pad grows with the longest segment.
Box path_box(const std::vector<PointF>& pts, size_t from, float width) {
  Box box;
  float seg = 0;
  for (size_t i = from; i < pts.size(); ++i) {
    if (i > from) seg = std::max(seg, std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y));
  }
  const float pad = width + seg * 0.5f + 2.0f;
  for (size_t i = from; i < pts.size(); ++i) box.add(pts[i], pad);
  return box;
}

Box item_box(const ShotItem& item) {
  Box box;
  if (const auto* st = std::get_if<Stroke>(&item)) return path_box(st->pts, 0, st->size);
  if (const auto* m = std::get_if<EraseMark>(&item)) return path_box(m->pts, 0, m->size);
  if (const auto* sh = std::get_if<Shape>(&item)) {
    const float pad = sh->thickness + 2.0f;
    box.add(sh->a, pad);
    box.add(sh->b, pad);
    if (sh->kind == ShapeKind::Arrow || sh->kind == ShapeKind::DoubleArrow) {
      for (PointF p : arrow_head(sh->a, sh->b, sh->thickness, sh->head)) box.add(p, pad);
      if (sh->kind == ShapeKind::DoubleArrow)
        for (PointF p : arrow_head(sh->b, sh->a, sh->thickness, sh->head)) box.add(p, pad);
    }
    return box;
  }
  if (const auto* t = std::get_if<TextItem>(&item)) {
    float w = t->w, h = t->h;
    if (w <= 0 || h <= 0) {  // a guess: wide glyphs, tall lines
      size_t longest = 0, cur = 0, lines = 1;
      for (wchar_t c : t->text) {
        if (c == L'\n') {
          ++lines;
          cur = 0;
        } else {
          longest = std::max(longest, ++cur);
        }
      }
      w = float(longest) * t->size * 0.75f + t->size;
      h = float(lines) * t->size * 1.5f;
    }
    const float pad = t->size * 0.3f + 2.0f;  // italic and glyph overhang
    box.add(t->pos, pad);
    box.add({t->pos.x + w, t->pos.y + h}, pad);
  }
  return box;
}

// `b` is `a` with more points (the same stroke or eraser drag, grown): the box of its changed end. False otherwise.
bool grown(const ShotItem& a, const ShotItem& b, Box& out) {
  auto ends = [&](const std::vector<PointF>& pa, const std::vector<PointF>& pb, float width) {
    if (pa.empty() || pb.size() < pa.size() || !std::equal(pa.begin(), pa.end(), pb.begin())) return false;
    // Adding a point reshapes the curve from three points back (Catmull-Rom) and moves the end cap.
    out = path_box(pb, pa.size() >= 3 ? pa.size() - 3 : 0, width);
    return true;
  };
  if (const auto* sa = std::get_if<Stroke>(&a)) {
    const auto* sb = std::get_if<Stroke>(&b);
    if (!sb) return false;
    Stroke x = *sa, y = *sb;
    x.pts.clear();
    y.pts.clear();
    return x == y && ends(sa->pts, sb->pts, sa->size);
  }
  if (const auto* ma = std::get_if<EraseMark>(&a)) {
    const auto* mb = std::get_if<EraseMark>(&b);
    return mb && ma->size == mb->size && ends(ma->pts, mb->pts, ma->size);
  }
  return false;
}

// `a` shown is now `b`: nothing, the grown end, or both whole.
void changed_pair(const ShotItem* a, const ShotItem* b, Box& acc) {
  if (a && b && *a == *b) return;
  Box end;
  if (a && b && grown(*a, *b, end)) {
    acc.add(end);
    return;
  }
  if (a) acc.add(item_box(*a));
  if (b) acc.add(item_box(*b));
}

}  // namespace

RectI ink_bounds(const ShotItem& item) { return item_box(item).rect(); }

RectI marks_changed(const MarksSnapshot& before, const MarksSnapshot& after) {
  Box acc;
  const ItemList& a = before.items;
  const ItemList& b = after.items;
  const ShotItem* a_live = before.live ? &*before.live : nullptr;
  const ShotItem* b_live = after.live ? &*after.live : nullptr;
  // Items are shared and never change, so the same item is equal at once; only different ones compare values.
  const auto same_item = [&](size_t i, size_t j) { return a.ptr(i) == b.ptr(j) || a[i] == b[j]; };
  const auto same_start = [&](size_t n) {
    if (a.same(b)) return true;
    for (size_t i = 0; i < n; ++i)
      if (!same_item(i, i)) return false;
    return true;
  };
  // The live item committed: the new last item is what was on show as live.
  if (a_live && !b_live && b.size() == a.size() + 1 && same_start(a.size())) {
    changed_pair(a_live, &b.back(), acc);
    return acc.rect();
  }
  // The items: the run between their common start and common end changed.
  size_t pre = 0;
  if (a.same(b)) pre = a.size();
  while (pre < a.size() && pre < b.size() && same_item(pre, pre)) ++pre;
  size_t post = 0;
  while (post < a.size() - pre && post < b.size() - pre && same_item(a.size() - 1 - post, b.size() - 1 - post)) ++post;
  const size_t na = a.size() - pre - post, nb = b.size() - pre - post;
  if (na == 1 && nb == 1) {
    changed_pair(&a[pre], &b[pre], acc);
  } else {
    for (size_t i = 0; i < na; ++i) acc.add(item_box(a[pre + i]));
    for (size_t i = 0; i < nb; ++i) acc.add(item_box(b[pre + i]));
  }
  changed_pair(a_live, b_live, acc);
  return acc.rect();
}

}  // namespace javil
