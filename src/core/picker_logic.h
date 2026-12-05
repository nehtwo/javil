#pragma once
// Pure logic of the picker overlay: no windows, no drawing. Coordinates are physical virtual-desktop px.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/selection.h"

namespace javil {

// What the user picked. `rect` is even-sized for Region/Desktop; `hwnd` is 0 outside Window mode; `pid` owns the
// picked window (Window mode) or the window at the centre of the rect (other modes), 0 if none.
struct CaptureTarget {
  CaptureMode mode;
  RectI rect;
  uint64_t hwnd;
  uint32_t pid;
  std::vector<size_t> monitors;
};

// "region", "desktop", "window", "screen" (the --record / --pick argument).
std::wstring_view mode_key(CaptureMode m);
std::optional<CaptureMode> mode_from_key(std::wstring_view key);

// `REC MODE  (*) REGION  ( ) DESKTOP  ( ) WINDOW  ( ) SCREEN   [ ESC ]` with `current` starred.
std::wstring mode_bar_text(CaptureMode current);

// The clickable parts of mode_bar_text, as [begin, end) character ranges. `mode` is empty for `[ ESC ]`.
struct ModeBarPart {
  size_t begin, end;
  std::optional<CaptureMode> mode;
};
std::vector<ModeBarPart> mode_bar_parts();

// Keys 1-4 (top row or numpad) switch mode.
std::optional<CaptureMode> mode_for_key(unsigned vk);

// Square grips of side `size`, centred on the corners and edge midpoints of a selection.
enum class Grip { None, Left, Top, Right, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };
inline constexpr Grip kGrips[] = {Grip::TopLeft, Grip::TopRight, Grip::BottomLeft, Grip::BottomRight,
                                  Grip::Left,    Grip::Top,      Grip::Right,      Grip::Bottom};
RectI grip_rect(RectI r, Grip g, int size);
// Corners win over edges where they overlap.
Grip grip_at(RectI r, PointI p, int size);
// `r` as it was when the grip was pressed, with the gripped edges moved to `p`, normalised and clamped.
RectI drag_grip(RectI r, Grip g, PointI p, RectI clamp);

// `r` moved by (dx, dy), its size kept, then slid back inside `clamp` (when it fits there).
RectI move_rect(RectI r, int dx, int dy, RectI clamp);

// The pointer shape over a selection: a cross to drag a new one, four-way arrows to move it, a resize arrow per grip.
enum class PickCursor { Cross, Move, SizeNWSE, SizeNESW, SizeWE, SizeNS };
PickCursor grip_cursor(Grip g);  // Cross for Grip::None

// Region / Desktop selection, shared by every picker (screenshots, GIFs, videos): drag a new rectangle, then adjust
// the settled one by its grips or move it by dragging inside it.
class RegionSelect {
 public:
  enum class Press { NewDrag, Grip, Move };

  // A selection is usable once even_rect() of it is at least `min_side` px each way.
  RegionSelect(CaptureMode mode, std::vector<MonitorInfo> mons, int min_side = 64);
  // What a press at `p` would do: a grip or the inside of a settled selection adjusts it, anywhere else starts anew.
  Press hit(PointI p, int grip_size) const;
  Press press(PointI p, int grip_size);
  void move(PointI p);
  // A new drag that ends unusable clears the selection; an adjustment that ends unusable is undone.
  void release(PointI p);
  void clear();
  // A settled selection made some other way (a window, a whole screen), clamped as a drag started at its centre.
  void set(RectI r);

  bool active() const { return drag_ != Drag::None; }
  bool new_drag() const { return drag_ == Drag::New; }
  bool moving() const { return drag_ == Drag::Move; }
  const std::optional<RectI>& rect() const { return rect_; }
  // The monitor a Region selection is clamped to, else the desktop bounds.
  RectI clamp_bounds() const { return clamp_; }
  bool usable(RectI r) const;
  bool confirmable() const;
  // The pointer shape at `p`: during a drag, the drag's own; otherwise what a press there would do.
  PickCursor cursor_at(PointI p, int grip_size) const;

 private:
  enum class Drag { None, New, Grip, Move };
  RectI clamp_for(PointI p) const;
  // A right or bottom edge one pixel short of the clamp or a monitor's edge goes to that edge: the pointer can only
  // reach the last pixel, not the edge past it.
  RectI snap_far_edges(RectI r) const;

  CaptureMode mode_;
  std::vector<MonitorInfo> mons_;
  int min_side_;
  std::optional<RectI> rect_;
  Drag drag_ = Drag::None;
  Grip grip_ = Grip::None;
  PointI start_{0, 0};
  RectI at_press_{0, 0, 0, 0};
  RectI clamp_{0, 0, 0, 0};
};

// Top-left of the size tag row (the tag, and [ RECORD ] once the selection is confirmable): right-aligned with
// `sel`, `gap` below it, else above it, else inside at its bottom; always inside `mon` horizontally.
PointI tag_row_position(RectI sel, Size row, RectI mon, int gap);

// Top-left of the size tag while a selection is being dragged: at the corner of `sel` nearest `pointer`, outside it
// (below a bottom corner, above a top corner), else inside that corner; aligned with the corner's side and always
// inside `mon` horizontally.
PointI drag_tag_position(RectI sel, PointI pointer, Size tag, RectI mon, int gap);

// "1280 × 720" for even_rect(r).
std::wstring size_tag_text(RectI r);
// s, or its first max_chars - 3 characters followed by "..." when longer than max_chars.
std::wstring trim_to_chars(std::wstring_view s, size_t max_chars);
// The 50% dim checker: true where pixel (x, y) is a `base` dot of side `dot`.
bool dim_dot(int x, int y, int dot);
// One line: `mode=region rect=l,t,r,b size=WxH hwnd=0x0 pid=0 monitors=0,1`.
std::wstring format_target(const CaptureTarget& t);

}  // namespace javil
