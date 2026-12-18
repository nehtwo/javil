#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/resolution.h"

namespace javil {

// All coordinates are physical pixels in virtual-desktop space.
struct PointI {
  int x, y;
  bool operator==(const PointI&) const = default;
};

struct MonitorInfo {
  RectI bounds;
  uint64_t id;
  int refresh_hz;
  bool hdr;
};

enum class CaptureMode { Region, Desktop, Window, Screen };

struct WindowInfo {
  uint64_t hwnd;
  RectI bounds;
  bool visible, cloaked, minimized, own;
  uint32_t pid;
  std::wstring title;
};

bool contains(const RectI& r, PointI p);  // right/bottom exclusive
RectI intersect(const RectI& a, const RectI& b);  // may be empty (w() or h() <= 0)
RectI unite(const RectI& a, const RectI& b);      // bounding box

RectI normalize(PointI a, PointI b);
std::optional<size_t> monitor_at(PointI p, std::span<const MonitorInfo> mons);
RectI desktop_bounds(std::span<const MonitorInfo> mons);
RectI region_for_drag(PointI start, PointI now, CaptureMode mode, std::span<const MonitorInfo> mons);
std::optional<size_t> primary_monitor(std::span<const MonitorInfo> mons);  // the one whose bounds start at (0,0)
std::vector<size_t> monitors_touching(RectI r, std::span<const MonitorInfo> mons);
RectI even_rect(RectI r);
bool is_usable_region(RectI r);
std::optional<size_t> pick_window(PointI p, std::span<const WindowInfo> z_order_top_first);
// Where the recording control bar goes: centred under `recorded`, else above it, else inside it at the bottom,
// always on `monitor` (x and, for the inside fallback, y clamped to it).
PointI control_bar_position(RectI recorded, Size bar, RectI monitor, int gap);

}  // namespace javil
