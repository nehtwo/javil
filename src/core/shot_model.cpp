#include "core/shot_model.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace javil {
namespace {

constexpr float kPi = 3.14159265358979f;

PointF operator+(PointF a, PointF b) { return {a.x + b.x, a.y + b.y}; }
PointF operator-(PointF a, PointF b) { return {a.x - b.x, a.y - b.y}; }
PointF operator*(PointF a, float k) { return {a.x * k, a.y * k}; }
float length(PointF v) { return std::sqrt(v.x * v.x + v.y * v.y); }
PointF unit(PointF v) {
  const float l = length(v);
  return l > 1e-6f ? v * (1.0f / l) : PointF{1, 0};
}

struct Box {
  float l, t, r, b;
};
Box box_of(PointF a, PointF b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)}; }

bool polygon_contains(const std::vector<PointF>& poly, PointF p) {
  bool in = false;
  for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
    if ((poly[i].y > p.y) != (poly[j].y > p.y) &&
        p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
      in = !in;
  }
  return in;
}

float polyline_distance(const std::vector<PointF>& pts, PointF p, bool closed) {
  if (pts.empty()) return 1e9f;
  if (pts.size() == 1) return length(p - pts[0]);
  float d = 1e9f;
  for (size_t i = 1; i < pts.size(); ++i) d = std::min(d, segment_distance(p, pts[i - 1], pts[i]));
  if (closed) d = std::min(d, segment_distance(p, pts.back(), pts.front()));
  return d;
}

// The ellipse in a box, as a polygon (for hit testing).
std::vector<PointF> ellipse_points(Box b) {
  std::vector<PointF> out;
  const float cx = (b.l + b.r) / 2, cy = (b.t + b.b) / 2, rx = (b.r - b.l) / 2, ry = (b.b - b.t) / 2;
  for (int i = 0; i < 48; ++i) {
    const float a = 2 * kPi * float(i) / 48.0f;
    out.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
  }
  return out;
}

std::vector<PointF> outline_of(const Shape& s) {
  const Box b = box_of(s.a, s.b);
  switch (s.kind) {
    case ShapeKind::Line:
    case ShapeKind::Arrow:
    case ShapeKind::DoubleArrow: return {s.a, s.b};
    case ShapeKind::Rectangle:
    case ShapeKind::RoundedRect: return {{b.l, b.t}, {b.r, b.t}, {b.r, b.b}, {b.l, b.b}};
    case ShapeKind::Ellipse: return ellipse_points(b);
    default: return shape_polygon(s.kind, s.a, s.b);
  }
}

bool is_closed(ShapeKind k) { return k != ShapeKind::Line && k != ShapeKind::Arrow && k != ShapeKind::DoubleArrow; }

}  // namespace

ItemList::ItemList(std::initializer_list<ShotItem> items) {
  Ptrs ptrs;
  ptrs.reserve(items.size());
  for (const ShotItem& it : items) ptrs.push_back(std::make_shared<const ShotItem>(it));
  set(std::move(ptrs));
}

ItemList::ItemList(Ptrs items) { set(std::move(items)); }

const ItemList::Ptrs& ItemList::ptrs() const {
  static const Ptrs kNone;
  return list_ ? *list_ : kNone;
}

void ItemList::set(Ptrs items) {
  if (items.empty()) list_.reset();
  else list_ = std::make_shared<const Ptrs>(std::move(items));
}

bool ItemList::operator==(const ItemList& o) const {
  if (same(o)) return true;
  if (size() != o.size()) return false;
  for (size_t i = 0; i < size(); ++i)
    if (ptr(i) != o.ptr(i) && !(*ptr(i) == *o.ptr(i))) return false;
  return true;
}

void ItemList::push_back(ShotItem item) {
  Ptrs next;
  next.reserve(size() + 1);
  next = ptrs();
  next.push_back(std::make_shared<const ShotItem>(std::move(item)));
  set(std::move(next));
}

void ItemList::pop_back() {
  if (empty()) return;
  set(Ptrs(ptrs().begin(), ptrs().end() - 1));
}

void ItemList::replace_back(ShotItem item) {
  if (empty()) return;
  Ptrs next = ptrs();
  next.back() = std::make_shared<const ShotItem>(std::move(item));
  set(std::move(next));
}

void ShotDoc::add(ShotItem item) {
  undo_.push_back(items_);
  redo_.clear();
  items_.push_back(std::move(item));
}

void ShotDoc::begin_change() {
  if (changing_) return;
  changing_ = true;
  before_ = items_;
}

void ShotDoc::end_change() {
  if (!changing_) return;
  changing_ = false;
  // Items are never changed in place, so a drag that changed nothing left the same items (usually the same list).
  if (!(before_ == items_)) {
    undo_.push_back(std::move(before_));
    redo_.clear();
  }
  before_.clear();
}

bool ShotDoc::clear() {
  if (items_.empty()) return false;
  undo_.push_back(std::move(items_));
  redo_.clear();
  items_.clear();
  return true;
}

bool ShotDoc::undo() {
  if (undo_.empty()) return false;
  redo_.push_back(std::move(items_));
  items_ = std::move(undo_.back());
  undo_.pop_back();
  return true;
}

bool ShotDoc::redo() {
  if (redo_.empty()) return false;
  undo_.push_back(std::move(items_));
  items_ = std::move(redo_.back());
  redo_.pop_back();
  return true;
}

PointF smooth_point(PointF last, PointF raw, float smooth) {
  const float k = 1.0f - 0.88f * std::clamp(smooth, 0.0f, 1.0f);
  return last + (raw - last) * k;
}

bool far_enough(PointF a, PointF b, float min_step) { return length(b - a) >= min_step; }

std::vector<Bezier> smooth_curve(const std::vector<PointF>& p) {
  std::vector<Bezier> out;
  if (p.size() < 2) return out;
  for (size_t i = 0; i + 1 < p.size(); ++i) {
    const PointF p0 = p[i == 0 ? 0 : i - 1], p1 = p[i], p2 = p[i + 1], p3 = p[i + 2 < p.size() ? i + 2 : i + 1];
    out.push_back({p1, p1 + (p2 - p0) * (1.0f / 6.0f), p2 - (p3 - p1) * (1.0f / 6.0f), p2});
  }
  return out;
}

std::vector<PointF> calligraphy_outline(const std::vector<PointF>& pts, float size) {
  std::vector<PointF> out;
  if (pts.empty()) return out;
  // The nib is a line at 45 degrees; its half-extent offsets each point, scaled by how square-on the stroke is.
  const PointF nib = PointF{1, -1} * (0.7071f * size / 2.0f);
  std::vector<PointF> left, right;
  for (size_t i = 0; i < pts.size(); ++i) {
    const PointF dir = unit(pts[std::min(i + 1, pts.size() - 1)] - pts[i > 0 ? i - 1 : 0]);
    const float across = std::abs(dir.x * 0.7071f + dir.y * 0.7071f);  // |sin| of stroke vs nib angle
    const float k = 0.25f + 0.75f * across;
    left.push_back(pts[i] + nib * k);
    right.push_back(pts[i] - nib * k);
  }
  out = left;
  out.insert(out.end(), right.rbegin(), right.rend());
  return out;
}

std::vector<PointF> arrow_head(PointF from, PointF tip, float thickness, ArrowHead head) {
  const PointF d = unit(tip - from), n{-d.y, d.x};
  const float len = std::max(10.0f, thickness * 4.0f), half = std::max(6.0f, thickness * 2.6f);
  const PointF back = tip - d * len;
  const PointF l = back + n * half, r = back - n * half;
  if (head == ArrowHead::Filled) return {tip, l, r};
  return {l, tip, r};  // barbs: drawn as a polyline
}

PointF shaft_end(PointF from, PointF tip, float thickness, ArrowHead head) {
  if (head != ArrowHead::Filled) return tip;
  const float len = std::max(10.0f, thickness * 4.0f);
  return tip - unit(tip - from) * (len * 0.6f);
}

std::vector<PointF> shape_polygon(ShapeKind kind, PointF a, PointF b) {
  const Box x = box_of(a, b);
  const float cx = (x.l + x.r) / 2, cy = (x.t + x.b) / 2;
  switch (kind) {
    case ShapeKind::Triangle: return {{cx, x.t}, {x.r, x.b}, {x.l, x.b}};
    case ShapeKind::Diamond: return {{cx, x.t}, {x.r, cy}, {cx, x.b}, {x.l, cy}};
    case ShapeKind::Star: {
      std::vector<PointF> out;
      const float rx = (x.r - x.l) / 2, ry = (x.b - x.t) / 2;
      for (int i = 0; i < 10; ++i) {
        const float ang = -kPi / 2 + float(i) * kPi / 5;
        const float k = (i % 2 == 0) ? 1.0f : 0.42f;
        out.push_back({cx + rx * k * std::cos(ang), cy + ry * k * std::sin(ang)});
      }
      return out;
    }
    default: return {};
  }
}

PointF constrain_shape(ShapeKind kind, PointF a, PointF b) {
  const PointF d = b - a;
  if (!is_closed(kind)) {
    // Snap to the nearest multiple of 45 degrees, keeping the length.
    const float ang = std::round(std::atan2(d.y, d.x) / (kPi / 4)) * (kPi / 4);
    const float len = length(d);
    return {a.x + len * std::cos(ang), a.y + len * std::sin(ang)};
  }
  const float side = std::max(std::abs(d.x), std::abs(d.y));
  return {a.x + (d.x < 0 ? -side : side), a.y + (d.y < 0 ? -side : side)};
}

std::vector<float> dash_pattern(LineStyle style) {
  switch (style) {
    case LineStyle::Dashed: return {3.0f, 2.0f};
    case LineStyle::Dotted: return {0.01f, 2.0f};  // with round caps: dots
    case LineStyle::DashDot: return {3.0f, 1.6f, 0.01f, 1.6f};
    default: return {};
  }
}

float segment_distance(PointF p, PointF a, PointF b) {
  const PointF ab = b - a;
  const float l2 = ab.x * ab.x + ab.y * ab.y;
  if (l2 < 1e-9f) return length(p - a);
  const float t = std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / l2, 0.0f, 1.0f);
  return length(p - (a + ab * t));
}

bool item_hit(const ShotItem& item, PointF c, float r) {
  if (const auto* s = std::get_if<Stroke>(&item)) return polyline_distance(s->pts, c, false) <= r + s->size / 2;
  if (const auto* s = std::get_if<Shape>(&item)) {
    const auto pts = outline_of(*s);
    if (s->filled && is_closed(s->kind) && pts.size() >= 3 && polygon_contains(pts, c)) return true;
    return polyline_distance(pts, c, is_closed(s->kind)) <= r + s->thickness / 2;
  }
  const auto* tp = std::get_if<TextItem>(&item);
  if (!tp) return false;  // an EraseMark
  const auto& t = *tp;
  return c.x + r >= t.pos.x && c.x - r <= t.pos.x + t.w && c.y + r >= t.pos.y && c.y - r <= t.pos.y + t.h;
}

bool erase_items_at(ItemList& items, PointF c, float r) {
  return items.remove_if([&](const ShotItem& item) { return item_hit(item, c, r); });
}

void begin_erase_mark(ItemList& items, PointF c, float size) { items.push_back(EraseMark{{c}, size}); }

void extend_erase_mark(ItemList& items, PointF c) {
  if (items.empty()) return;
  const auto* m = std::get_if<EraseMark>(&items.back());
  if (!m || m->pts.empty() || !far_enough(m->pts.back(), c, 1.0f)) return;
  EraseMark grown = *m;  // items never change in place: the longer mark replaces it
  grown.pts.push_back(c);
  items.replace_back(std::move(grown));
}

namespace {

// Whether an item may have drawn ink within r of c: wider than item_hit, so it also covers arrowheads, rounded corners
// (inside the sharp outline), square marker ends and text overhangs. It decides whether an eraser drag touched
// anything; keeping a mark that touched nothing costs an empty undo step, while dropping one that did would bring
// back ink the user just saw erased.
bool ink_near(const ShotItem& item, PointF c, float r) {
  if (item_hit(item, c, r)) return true;
  if (const auto* s = std::get_if<Stroke>(&item)) return polyline_distance(s->pts, c, false) <= r + s->size * 0.75f + 1;
  if (const auto* s = std::get_if<Shape>(&item)) {
    const float reach = r + s->thickness / 2 + 1;
    auto near_head = [&](PointF from, PointF tip) {
      const auto h = arrow_head(from, tip, s->thickness, s->head);
      return polygon_contains(h, c) || polyline_distance(h, c, true) <= reach;
    };
    if (s->kind == ShapeKind::Arrow) return near_head(s->a, s->b);
    if (s->kind == ShapeKind::DoubleArrow) return near_head(s->a, s->b) || near_head(s->b, s->a);
    if (s->kind == ShapeKind::RoundedRect) {  // a corner arc lies up to 0.3 of its radius inside the sharp corner
      const Box b = box_of(s->a, s->b);
      const float rad = std::min({(b.r - b.l) / 4, (b.b - b.t) / 4, 24.0f});
      return polyline_distance(outline_of(*s), c, true) <= reach + rad * 0.3f;
    }
    return false;
  }
  if (const auto* t = std::get_if<TextItem>(&item)) {
    const float m = r + t->size * 0.25f;
    return c.x + m >= t->pos.x && c.x - m <= t->pos.x + t->w && c.y + m >= t->pos.y && c.y - m <= t->pos.y + t->h;
  }
  return false;
}

}  // namespace

bool erase_mark_touches(const ItemList& items, size_t mark) {
  if (mark >= items.size()) return false;
  const auto* m = std::get_if<EraseMark>(&items[mark]);
  if (!m || m->pts.empty()) return false;
  const float r = m->size / 2;
  // Sample the path at most a quarter of the radius apart, so a fast drag between two far points that crosses thin
  // ink counts the way it is drawn.
  const float step = std::max(0.5f, r / 4);
  auto touches_at = [&](PointF p) {
    for (size_t i = 0; i < mark; ++i)
      if (ink_near(items[i], p, r)) return true;
    return false;
  };
  if (touches_at(m->pts[0])) return true;
  for (size_t k = 1; k < m->pts.size(); ++k) {
    const PointF a = m->pts[k - 1], d = m->pts[k] - a;
    const int n = std::max(1, int(std::ceil(length(d) / step)));
    for (int j = 1; j <= n; ++j)
      if (touches_at(a + d * (float(j) / float(n)))) return true;
  }
  return false;
}

void drop_idle_erase_mark(ItemList& items) {
  if (!items.empty() && std::holds_alternative<EraseMark>(items.back()) && !erase_mark_touches(items, items.size() - 1))
    items.pop_back();
}

bool has_ink(const ItemList& items) {
  return std::any_of(items.begin(), items.end(), [](const ShotItem& i) { return !std::holds_alternative<EraseMark>(i); });
}

std::vector<int> first_mark_after(const ItemList& items) {
  std::vector<int> out(items.size(), -1);
  int next = -1;
  for (size_t i = items.size(); i-- > 0;) {
    if (std::holds_alternative<EraseMark>(items[i])) {
      next = int(i);
    } else {
      out[i] = next;
    }
  }
  return out;
}

RectI place_toolbar(RectI sel, RectI screen, int bar_w, int bar_h, int gap) {
  const int cx = (sel.l + sel.r) / 2;
  int left = std::clamp(cx - bar_w / 2, screen.l + gap, std::max(screen.l + gap, screen.r - gap - bar_w));
  if (sel.b + gap + bar_h <= screen.b - gap) return {left, sel.b + gap, left + bar_w, sel.b + gap + bar_h};
  if (sel.t - gap - bar_h >= screen.t + gap) return {left, sel.t - gap - bar_h, left + bar_w, sel.t - gap};
  // Beside it, level with its bottom (kept on the screen).
  const int side_b = std::clamp(sel.b, screen.t + gap + bar_h, screen.b - gap);
  if (sel.r + gap + bar_w <= screen.r - gap)
    return {sel.r + gap, side_b - bar_h, sel.r + gap + bar_w, side_b};
  if (sel.l - gap - bar_w >= screen.l + gap)
    return {sel.l - gap - bar_w, side_b - bar_h, sel.l - gap, side_b};
  // No room outside: inside the selection's bottom-right corner, kept on the screen.
  const int r = std::min(sel.r, screen.r) - gap, b = std::min(sel.b, screen.b) - gap;
  left = std::max(screen.l + gap, r - bar_w);
  const int top = std::max(screen.t + gap, b - bar_h);
  return {left, top, left + bar_w, top + bar_h};
}

RectI place_menu(RectI bar, RectI screen, int menu_w, int menu_h, int gap) {
  const int left = std::clamp(bar.l, screen.l + gap, std::max(screen.l + gap, screen.r - gap - menu_w));
  if (bar.b + gap + menu_h <= screen.b - gap) return {left, bar.b + gap, left + menu_w, bar.b + gap + menu_h};
  const int top = std::max(screen.t + gap, bar.t - gap - menu_h);
  return {left, top, left + menu_w, top + menu_h};
}

RectI first_clear(std::initializer_list<RectI> options, std::initializer_list<RectI> avoid, RectI screen) {
  auto meets = [](RectI a, RectI b) {
    return a.w() > 0 && a.h() > 0 && b.w() > 0 && b.h() > 0 && a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b;
  };
  for (const RectI& r : options) {
    if (r.l < screen.l || r.t < screen.t || r.r > screen.r || r.b > screen.b) continue;
    if (std::none_of(avoid.begin(), avoid.end(), [&](RectI a) { return meets(r, a); })) return r;
  }
  return options.size() ? *options.begin() : RectI{0, 0, 0, 0};
}

RectI dodge_rec_bar(RectI t, RectI k, RectI area, RectI screen, int gap) {
  const int w = t.w(), h = t.h();
  auto at = [&](int l, int y) { return RectI{l, y, l + w, y + h}; };
  const int beside_t = std::clamp(t.t, screen.t, screen.b - h);
  const int level_t = std::clamp(k.b - h, screen.t, screen.b - h);  // level with the bar's bottom
  const std::initializer_list<RectI> options = {t,
                                                at(t.l, k.t - gap - h),
                                                at(t.l, k.b + gap),
                                                at(k.l - gap - w, level_t),
                                                at(k.r + gap, level_t),
                                                at(k.l - gap - w, beside_t),
                                                at(k.r + gap, beside_t)};
  const RectI off_both = first_clear(options, {k, area}, screen);
  auto meets = [](RectI a, RectI b) { return a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b; };
  const bool on_screen = off_both.l >= screen.l && off_both.t >= screen.t && off_both.r <= screen.r &&
                         off_both.b <= screen.b;
  if (on_screen && !meets(off_both, k) && !meets(off_both, area)) return off_both;
  return first_clear(options, {k}, screen);
}

RectI place_timeline(RectI sel, RectI screen, RectI bar, int w, int h, int gap) {
  const int left = std::clamp(bar.l, screen.l + gap, std::max(screen.l + gap, screen.r - gap - w));
  auto at = [&](int top) { return RectI{left, top, left + w, top + h}; };
  if (bar.b <= sel.t) {  // toolbar above: below the selection, else inside its bottom edge
    if (sel.b + gap + h <= screen.b - gap) return at(sel.b + gap);
    return at(std::max(screen.t + gap, std::min(sel.b, screen.b) - gap - h));
  }
  if (bar.t >= sel.b && sel.t - gap - h >= screen.t + gap) return at(sel.t - gap - h);
  return at(std::max(sel.t, screen.t) + gap);
}

namespace {

std::wstring ini_read(const std::wstring& path, const wchar_t* key) {
  wchar_t buf[512]{};
  GetPrivateProfileStringW(L"shot", key, L"", buf, 512, path.c_str());
  return buf;
}
float ini_float(const std::wstring& path, const wchar_t* key, float def, float lo, float hi) {
  const std::wstring v = ini_read(path, key);
  if (v.empty()) return def;
  wchar_t* end = nullptr;
  const float f = std::wcstof(v.c_str(), &end);
  return (end && *end == 0 && f >= lo && f <= hi) ? f : def;
}
int ini_int(const std::wstring& path, const wchar_t* key, int def, int lo, int hi) {
  return int(ini_float(path, key, float(def), float(lo), float(hi)));
}
Rgb ini_colour(const std::wstring& path, const wchar_t* key, Rgb def) {
  const std::wstring v = ini_read(path, key);
  if (v.size() != 6) return def;
  wchar_t* end = nullptr;
  const unsigned long n = std::wcstoul(v.c_str(), &end, 16);
  if (!end || *end) return def;
  return {uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)};
}
std::wstring hex(Rgb c) {
  wchar_t b[8];
  swprintf_s(b, L"%02X%02X%02X", c.r, c.g, c.b);
  return b;
}
std::wstring num(float f) {
  wchar_t b[32];
  swprintf_s(b, L"%g", double(f));
  return b;
}

}  // namespace

ShotSettings load_shot_settings(const std::wstring& p) {
  ShotSettings s;
  s.draw.brush = BrushType(ini_int(p, L"draw_brush", int(s.draw.brush), 0, 3));
  s.draw.size = ini_float(p, L"draw_size", s.draw.size, 1, 40);
  s.draw.colour = ini_colour(p, L"draw_colour", s.draw.colour);
  s.draw.opacity = ini_float(p, L"draw_opacity", s.draw.opacity, 0.1f, 1);
  s.draw.smooth = ini_float(p, L"draw_smooth", s.draw.smooth, 0, 1);
  s.marker.type = MarkerType(ini_int(p, L"marker_type", int(s.marker.type), 0, 1));
  s.marker.size = ini_float(p, L"marker_size", s.marker.size, 4, 48);
  s.marker.colour = ini_colour(p, L"marker_colour", s.marker.colour);
  s.marker.opacity = ini_float(p, L"marker_opacity", s.marker.opacity, 0.1f, 1);
  const std::wstring font = ini_read(p, L"text_font");
  if (!font.empty()) s.text.font = font;
  s.text.size = ini_float(p, L"text_size", s.text.size, 8, 120);
  s.text.colour = ini_colour(p, L"text_colour", s.text.colour);
  s.text.opacity = ini_float(p, L"text_opacity", s.text.opacity, 0.1f, 1);
  s.text.bold = ini_int(p, L"text_bold", s.text.bold ? 1 : 0, 0, 1) == 1;
  s.text.italic = ini_int(p, L"text_italic", s.text.italic ? 1 : 0, 0, 1) == 1;
  s.shape.kind = ShapeKind(ini_int(p, L"shape_kind", int(s.shape.kind), 0, 8));
  s.shape.line = LineStyle(ini_int(p, L"shape_line", int(s.shape.line), 0, 3));
  s.shape.head = ArrowHead(ini_int(p, L"shape_head", int(s.shape.head), 0, 2));
  s.shape.thickness = ini_float(p, L"shape_thickness", s.shape.thickness, 1, 24);
  s.shape.colour = ini_colour(p, L"shape_colour", s.shape.colour);
  s.shape.opacity = ini_float(p, L"shape_opacity", s.shape.opacity, 0.1f, 1);
  s.shape.filled = ini_int(p, L"shape_filled", s.shape.filled ? 1 : 0, 0, 1) == 1;
  s.eraser.size = ini_float(p, L"eraser_size", s.eraser.size, 4, 80);
  s.eraser.whole = ini_int(p, L"eraser_whole", s.eraser.whole ? 1 : 0, 0, 1) == 1;
  s.gif_quality = ini_int(p, L"gif_quality", s.gif_quality == GifQuality::Low ? 0 : 1, 0, 1) == 0 ? GifQuality::Low
                                                                                                  : GifQuality::High;
  return s;
}

bool save_shot_settings(const std::wstring& p, const ShotSettings& s) {
  bool ok = true;
  auto w = [&](const wchar_t* k, const std::wstring& v) {
    ok = WritePrivateProfileStringW(L"shot", k, v.c_str(), p.c_str()) != 0 && ok;
  };
  w(L"draw_brush", num(float(int(s.draw.brush))));
  w(L"draw_size", num(s.draw.size));
  w(L"draw_colour", hex(s.draw.colour));
  w(L"draw_opacity", num(s.draw.opacity));
  w(L"draw_smooth", num(s.draw.smooth));
  w(L"marker_type", num(float(int(s.marker.type))));
  w(L"marker_size", num(s.marker.size));
  w(L"marker_colour", hex(s.marker.colour));
  w(L"marker_opacity", num(s.marker.opacity));
  w(L"text_font", s.text.font);
  w(L"text_size", num(s.text.size));
  w(L"text_colour", hex(s.text.colour));
  w(L"text_opacity", num(s.text.opacity));
  w(L"text_bold", s.text.bold ? L"1" : L"0");
  w(L"text_italic", s.text.italic ? L"1" : L"0");
  w(L"shape_kind", num(float(int(s.shape.kind))));
  w(L"shape_line", num(float(int(s.shape.line))));
  w(L"shape_head", num(float(int(s.shape.head))));
  w(L"shape_thickness", num(s.shape.thickness));
  w(L"shape_colour", hex(s.shape.colour));
  w(L"shape_opacity", num(s.shape.opacity));
  w(L"shape_filled", s.shape.filled ? L"1" : L"0");
  w(L"eraser_size", num(s.eraser.size));
  w(L"eraser_whole", s.eraser.whole ? L"1" : L"0");
  w(L"gif_quality", s.gif_quality == GifQuality::Low ? L"0" : L"1");
  return ok;
}

}  // namespace javil
