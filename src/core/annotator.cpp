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

}  // namespace javil
