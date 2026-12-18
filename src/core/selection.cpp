#include "core/selection.h"

#include <algorithm>
#include <cstdint>

namespace javil {

bool contains(const RectI& r, PointI p) { return p.x >= r.l && p.x < r.r && p.y >= r.t && p.y < r.b; }

RectI intersect(const RectI& a, const RectI& b) {
  return {std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)};
}

RectI unite(const RectI& a, const RectI& b) {
  return {std::min(a.l, b.l), std::min(a.t, b.t), std::max(a.r, b.r), std::max(a.b, b.b)};
}

namespace {

int64_t dist2(const RectI& r, PointI p) {
  int64_t dx = p.x < r.l ? r.l - p.x : (p.x >= r.r ? p.x - (r.r - 1) : 0);
  int64_t dy = p.y < r.t ? r.t - p.y : (p.y >= r.b ? p.y - (r.b - 1) : 0);
  return dx * dx + dy * dy;
}

std::optional<size_t> nearest_monitor(PointI p, std::span<const MonitorInfo> mons) {
  if (auto i = monitor_at(p, mons)) return i;
  std::optional<size_t> best;
  int64_t best_d = 0;
  for (size_t i = 0; i < mons.size(); ++i) {
    int64_t d = dist2(mons[i].bounds, p);
    if (!best || d < best_d) {
      best = i;
      best_d = d;
    }
  }
  return best;
}

RectI clamp_to(RectI r, const RectI& m) {
  return {std::clamp(r.l, m.l, m.r), std::clamp(r.t, m.t, m.b), std::clamp(r.r, m.l, m.r),
          std::clamp(r.b, m.t, m.b)};
}

}  // namespace

RectI normalize(PointI a, PointI b) {
  return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
}

std::optional<size_t> monitor_at(PointI p, std::span<const MonitorInfo> mons) {
  for (size_t i = 0; i < mons.size(); ++i)
    if (contains(mons[i].bounds, p)) return i;
  return std::nullopt;
}

std::optional<size_t> primary_monitor(std::span<const MonitorInfo> mons) {
  for (size_t i = 0; i < mons.size(); ++i)
    if (mons[i].bounds.l == 0 && mons[i].bounds.t == 0) return i;
  return std::nullopt;
}

RectI desktop_bounds(std::span<const MonitorInfo> mons) {
  if (mons.empty()) return {0, 0, 0, 0};
  RectI u = mons[0].bounds;
  for (const auto& m : mons) {
    u.l = std::min(u.l, m.bounds.l);
    u.t = std::min(u.t, m.bounds.t);
    u.r = std::max(u.r, m.bounds.r);
    u.b = std::max(u.b, m.bounds.b);
  }
  return u;
}

RectI region_for_drag(PointI start, PointI now, CaptureMode mode, std::span<const MonitorInfo> mons) {
  RectI r = normalize(start, now);
  if (mons.empty()) return r;
  switch (mode) {
    case CaptureMode::Region: {
      auto i = nearest_monitor(start, mons);
      return clamp_to(r, mons[*i].bounds);
    }
    case CaptureMode::Desktop:
      return clamp_to(r, desktop_bounds(mons));
    case CaptureMode::Screen: {
      auto i = nearest_monitor(now, mons);
      return mons[*i].bounds;
    }
    case CaptureMode::Window:
      break;
  }
  return r;
}

std::vector<size_t> monitors_touching(RectI r, std::span<const MonitorInfo> mons) {
  std::vector<size_t> out;
  for (size_t i = 0; i < mons.size(); ++i) {
    const RectI& b = mons[i].bounds;
    if (r.l < b.r && r.r > b.l && r.t < b.b && r.b > b.t) out.push_back(i);
  }
  return out;
}

RectI even_rect(RectI r) {
  if (r.w() % 2 != 0) --r.r;
  if (r.h() % 2 != 0) --r.b;
  return r;
}

bool is_usable_region(RectI r) {
  RectI e = even_rect(r);
  return e.w() >= 64 && e.h() >= 64;
}

std::optional<size_t> pick_window(PointI p, std::span<const WindowInfo> z) {
  for (size_t i = 0; i < z.size(); ++i) {
    const auto& w = z[i];
    if (!w.visible || w.cloaked || w.minimized || w.own) continue;
    if (w.bounds.w() <= 0 || w.bounds.h() <= 0) continue;
    if (contains(w.bounds, p)) return i;
  }
  return std::nullopt;
}

PointI control_bar_position(RectI rec, Size bar, RectI mon, int gap) {
  int x = rec.l + (rec.w() - bar.w) / 2;
  x = std::max(mon.l, std::min(x, mon.r - bar.w));
  auto fits = [&](int y) { return y >= mon.t && y + bar.h <= mon.b; };
  int y = rec.b + gap;
  if (!fits(y)) {
    y = rec.t - gap - bar.h;
    if (!fits(y)) y = std::max(mon.t, std::min(rec.b - gap - bar.h, mon.b - bar.h));  // inside, on the monitor
  }
  return {x, y};
}

}  // namespace javil
