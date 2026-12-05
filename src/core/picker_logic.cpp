#include "core/picker_logic.h"

#include <algorithm>
#include <cstdlib>
#include <cwchar>

namespace javil {

namespace {

constexpr CaptureMode kModes[] = {CaptureMode::Region, CaptureMode::Desktop, CaptureMode::Window, CaptureMode::Screen};
constexpr const wchar_t* kModeLabels[] = {L"REGION", L"DESKTOP", L"WINDOW", L"SCREEN"};
constexpr const wchar_t* kModeKeys[] = {L"region", L"desktop", L"window", L"screen"};
constexpr wchar_t kBarPrefix[] = L"REC MODE  ";
constexpr wchar_t kBarEsc[] = L"[ ESC ]";

RectI clamp_rect(RectI r, const RectI& c) {
  return {std::clamp(r.l, c.l, c.r), std::clamp(r.t, c.t, c.b), std::clamp(r.r, c.l, c.r), std::clamp(r.b, c.t, c.b)};
}

}  // namespace

std::wstring_view mode_key(CaptureMode m) { return kModeKeys[static_cast<int>(m)]; }

std::optional<CaptureMode> mode_from_key(std::wstring_view key) {
  for (CaptureMode m : kModes)
    if (key == mode_key(m)) return m;
  return std::nullopt;
}

std::wstring mode_bar_text(CaptureMode current) {
  std::wstring s = kBarPrefix;
  for (CaptureMode m : kModes) {
    s += m == current ? L"(*) " : L"( ) ";
    s += kModeLabels[static_cast<int>(m)];
    s += m == CaptureMode::Screen ? L"   " : L"  ";
  }
  return s + kBarEsc;
}

std::vector<ModeBarPart> mode_bar_parts() {
  std::vector<ModeBarPart> parts;
  size_t at = std::wcslen(kBarPrefix);
  for (CaptureMode m : kModes) {
    const size_t len = 4 + std::wcslen(kModeLabels[static_cast<int>(m)]);
    parts.push_back({at, at + len, m});
    at += len + (m == CaptureMode::Screen ? 3 : 2);
  }
  parts.push_back({at, at + std::wcslen(kBarEsc), std::nullopt});
  return parts;
}

std::optional<CaptureMode> mode_for_key(unsigned vk) {
  if (vk >= '1' && vk <= '4') return kModes[vk - '1'];
  if (vk >= 0x61 && vk <= 0x64) return kModes[vk - 0x61];  // VK_NUMPAD1..4
  return std::nullopt;
}

RectI grip_rect(RectI r, Grip g, int size) {
  int cx = 0, cy = 0;
  switch (g) {
    case Grip::TopLeft: cx = r.l, cy = r.t; break;
    case Grip::TopRight: cx = r.r, cy = r.t; break;
    case Grip::BottomLeft: cx = r.l, cy = r.b; break;
    case Grip::BottomRight: cx = r.r, cy = r.b; break;
    case Grip::Left: cx = r.l, cy = r.t + r.h() / 2; break;
    case Grip::Right: cx = r.r, cy = r.t + r.h() / 2; break;
    case Grip::Top: cx = r.l + r.w() / 2, cy = r.t; break;
    case Grip::Bottom: cx = r.l + r.w() / 2, cy = r.b; break;
    case Grip::None: return {0, 0, 0, 0};
  }
  const int l = cx - size / 2, t = cy - size / 2;
  return {l, t, l + size, t + size};
}

Grip grip_at(RectI r, PointI p, int size) {
  for (Grip g : kGrips)  // corners first
    if (contains(grip_rect(r, g, size), p)) return g;
  return Grip::None;
}

RectI drag_grip(RectI r, Grip g, PointI p, RectI clamp) {
  const bool left = g == Grip::Left || g == Grip::TopLeft || g == Grip::BottomLeft;
  const bool right = g == Grip::Right || g == Grip::TopRight || g == Grip::BottomRight;
  const bool top = g == Grip::Top || g == Grip::TopLeft || g == Grip::TopRight;
  const bool bottom = g == Grip::Bottom || g == Grip::BottomLeft || g == Grip::BottomRight;
  if (left) r.l = p.x;
  if (right) r.r = p.x;
  if (top) r.t = p.y;
  if (bottom) r.b = p.y;
  return clamp_rect(normalize({r.l, r.t}, {r.r, r.b}), clamp);
}

RectI move_rect(RectI r, int dx, int dy, RectI clamp) {
  r = {r.l + dx, r.t + dy, r.r + dx, r.b + dy};
  auto slide = [](int& lo, int& hi, int min, int max) {
    if (hi - lo > max - min) return;  // it does not fit: leave it
    if (lo < min) hi += min - lo, lo = min;
    if (hi > max) lo -= hi - max, hi = max;
  };
  slide(r.l, r.r, clamp.l, clamp.r);
  slide(r.t, r.b, clamp.t, clamp.b);
  return r;
}

PickCursor grip_cursor(Grip g) {
  switch (g) {
    case Grip::TopLeft:
    case Grip::BottomRight: return PickCursor::SizeNWSE;
    case Grip::TopRight:
    case Grip::BottomLeft: return PickCursor::SizeNESW;
    case Grip::Left:
    case Grip::Right: return PickCursor::SizeWE;
    case Grip::Top:
    case Grip::Bottom: return PickCursor::SizeNS;
    case Grip::None: break;
  }
  return PickCursor::Cross;
}

RegionSelect::RegionSelect(CaptureMode mode, std::vector<MonitorInfo> mons, int min_side)
    : mode_(mode), mons_(std::move(mons)), min_side_(min_side) {}

RectI RegionSelect::clamp_for(PointI p) const {
  const auto mon = mode_ == CaptureMode::Region ? monitor_at(p, mons_) : std::nullopt;
  return mon ? mons_[*mon].bounds : desktop_bounds(mons_);
}

RectI RegionSelect::snap_far_edges(RectI r) const {
  auto snap = [](int& v, int edge) {
    if (v == edge - 1) v = edge;
  };
  const RectI was = r;
  snap(r.r, clamp_.r);
  snap(r.b, clamp_.b);
  for (const MonitorInfo& m : mons_) {  // a monitor beside or under it, within the clamp
    const RectI& b = m.bounds;
    if (b.r <= clamp_.r && was.t < b.b && was.b > b.t) snap(r.r, b.r);
    if (b.b <= clamp_.b && was.l < b.r && was.r > b.l) snap(r.b, b.b);
  }
  return r;
}

RegionSelect::Press RegionSelect::hit(PointI p, int grip_size) const {
  if (rect_ && !active()) {
    if (grip_at(*rect_, p, grip_size) != Grip::None) return Press::Grip;
    if (contains(*rect_, p)) return Press::Move;
  }
  return Press::NewDrag;
}

RegionSelect::Press RegionSelect::press(PointI p, int grip_size) {
  const Press what = hit(p, grip_size);
  start_ = p;
  switch (what) {
    case Press::Grip:
      drag_ = Drag::Grip;
      grip_ = grip_at(*rect_, p, grip_size);
      at_press_ = *rect_;
      break;
    case Press::Move:
      drag_ = Drag::Move;
      grip_ = Grip::None;
      at_press_ = *rect_;
      break;
    case Press::NewDrag:
      drag_ = Drag::New;
      grip_ = Grip::None;
      clamp_ = clamp_for(p);
      rect_ = region_for_drag(p, p, mode_, mons_);
      break;
  }
  return what;
}

void RegionSelect::move(PointI p) {
  switch (drag_) {
    case Drag::None: return;
    case Drag::New: rect_ = snap_far_edges(region_for_drag(start_, p, mode_, mons_)); return;
    case Drag::Grip: rect_ = snap_far_edges(drag_grip(at_press_, grip_, p, clamp_)); return;
    case Drag::Move: rect_ = move_rect(at_press_, p.x - start_.x, p.y - start_.y, clamp_); return;
  }
}

void RegionSelect::release(PointI p) {
  if (!active()) return;
  move(p);
  const Drag was = drag_;
  drag_ = Drag::None;
  grip_ = Grip::None;
  if (!usable(*rect_)) {
    if (was == Drag::New)
      rect_.reset();
    else
      rect_ = at_press_;
  }
}

void RegionSelect::clear() {
  rect_.reset();
  drag_ = Drag::None;
  grip_ = Grip::None;
}

void RegionSelect::set(RectI r) {
  clamp_ = clamp_for({r.l + r.w() / 2, r.t + r.h() / 2});
  rect_ = r;
  drag_ = Drag::None;
  grip_ = Grip::None;
}

bool RegionSelect::usable(RectI r) const {
  const RectI e = even_rect(r);
  return e.w() >= min_side_ && e.h() >= min_side_;
}

bool RegionSelect::confirmable() const { return rect_ && !active() && usable(*rect_); }

PickCursor RegionSelect::cursor_at(PointI p, int grip_size) const {
  switch (drag_) {
    case Drag::New: return PickCursor::Cross;
    case Drag::Grip: return grip_cursor(grip_);
    case Drag::Move: return PickCursor::Move;
    case Drag::None: break;
  }
  switch (hit(p, grip_size)) {
    case Press::Grip: return grip_cursor(grip_at(*rect_, p, grip_size));
    case Press::Move: return PickCursor::Move;
    case Press::NewDrag: break;
  }
  return PickCursor::Cross;
}

PointI tag_row_position(RectI sel, Size row, RectI mon, int gap) {
  auto fits = [&](int y) { return y >= mon.t && y + row.h <= mon.b; };
  int x = sel.r - row.w;
  int y = sel.b + gap;
  if (!fits(y)) {
    y = sel.t - gap - row.h;
    if (!fits(y)) {
      x = sel.r - gap - row.w;
      y = sel.b - gap - row.h;
    }
  }
  return {std::max(mon.l, std::min(x, mon.r - row.w)), y};
}

PointI drag_tag_position(RectI sel, PointI pointer, Size tag, RectI mon, int gap) {
  // The corner nearest the pointer.
  const bool right = std::abs(pointer.x - sel.r) < std::abs(pointer.x - sel.l);
  const bool bottom = std::abs(pointer.y - sel.b) < std::abs(pointer.y - sel.t);
  const PointI c{right ? sel.r : sel.l, bottom ? sel.b : sel.t};
  auto fits = [&](int y) { return y >= mon.t && y + tag.h <= mon.b; };
  const int outside = bottom ? c.y + gap : c.y - gap - tag.h;
  const int inside = bottom ? c.y - gap - tag.h : c.y + gap;
  const int x = right ? c.x - tag.w : c.x;
  return {std::max(mon.l, std::min(x, mon.r - tag.w)), fits(outside) ? outside : inside};
}

std::wstring size_tag_text(RectI r) {
  const RectI e = even_rect(r);
  return std::to_wstring(e.w()) + L" × " + std::to_wstring(e.h());
}

std::wstring trim_to_chars(std::wstring_view s, size_t max_chars) {
  if (s.size() <= max_chars) return std::wstring(s);
  if (max_chars <= 3) return std::wstring(max_chars, L'.');
  return std::wstring(s.substr(0, max_chars - 3)) + L"...";
}

bool dim_dot(int x, int y, int dot) {
  if (dot < 1) dot = 1;
  return ((x / dot + y / dot) & 1) == 0;
}

std::wstring format_target(const CaptureTarget& t) {
  wchar_t hwnd[32];
  swprintf_s(hwnd, L"0x%llX", static_cast<unsigned long long>(t.hwnd));
  std::wstring s = L"mode=" + std::wstring(mode_key(t.mode));
  s += L" rect=" + std::to_wstring(t.rect.l) + L"," + std::to_wstring(t.rect.t) + L"," + std::to_wstring(t.rect.r) +
       L"," + std::to_wstring(t.rect.b);
  s += L" size=" + std::to_wstring(t.rect.w()) + L"x" + std::to_wstring(t.rect.h());
  s += L" hwnd=" + std::wstring(hwnd) + L" pid=" + std::to_wstring(t.pid) + L" monitors=";
  for (size_t i = 0; i < t.monitors.size(); ++i) s += (i ? L"," : L"") + std::to_wstring(t.monitors[i]);
  return s;
}

}  // namespace javil
