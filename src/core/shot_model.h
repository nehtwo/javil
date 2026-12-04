#pragma once
// The screenshot editor's document and geometry, free of any window or graphics API: annotations (strokes,
// marker and highlighter, shapes and arrows, text), undo and redo, the eraser, input smoothing, and where the
// toolbar goes.
#include <cstdint>
#include <initializer_list>
#include <string>
#include <variant>
#include <vector>

#include "core/gif_logic.h"
#include "core/resolution.h"
#include "core/theme.h"

namespace javil {

struct PointF {
  float x = 0, y = 0;
  bool operator==(const PointF&) const = default;
};

enum class ShotTool { None, Draw, Marker, Text, Shape, Eraser };
enum class BrushType { Round, Calligraphy, Pencil, Dither };
enum class MarkerType { Marker, Highlighter };
enum class ShapeKind { Line, Arrow, DoubleArrow, Rectangle, RoundedRect, Ellipse, Triangle, Diamond, Star };
enum class LineStyle { Solid, Dashed, Dotted, DashDot };
enum class ArrowHead { Filled, Open, Thin };

// Tool settings, as the option menus show them.
struct DrawStyle {
  BrushType brush = BrushType::Round;
  float size = 4;
  Rgb colour{0xE5, 0x39, 0x35};
  float opacity = 1.0f;
  float smooth = 0.5f;  // 0 raw input .. 1 heavily smoothed
};
struct MarkerStyle {
  MarkerType type = MarkerType::Highlighter;
  float size = 18;
  Rgb colour{0xFF, 0xEB, 0x3B};
  float opacity = 0.45f;
};
struct TextStyleShot {
  std::wstring font = L"Segoe UI";
  float size = 28;
  Rgb colour{0xE5, 0x39, 0x35};
  float opacity = 1.0f;
  bool bold = true, italic = false;
};
struct ShapeStyle {
  ShapeKind kind = ShapeKind::Arrow;
  LineStyle line = LineStyle::Solid;
  ArrowHead head = ArrowHead::Filled;
  float thickness = 4;
  Rgb colour{0xE5, 0x39, 0x35};
  float opacity = 1.0f;
  bool filled = false;
};
struct EraserStyle {
  float size = 24;
  bool whole = false;  // whole items, rather than just the parts of strokes it passes over
};

// What each tool is set to; kept between screenshots in settings.ini ([shot]).
struct ShotSettings {
  DrawStyle draw;
  MarkerStyle marker;
  TextStyleShot text;
  ShapeStyle shape;
  EraserStyle eraser;
  GifQuality gif_quality = GifQuality::High;  // the GIF editor's LOW / HIGH
};
// Missing or invalid values keep their defaults, one by one.
ShotSettings load_shot_settings(const std::wstring& ini_path);
bool save_shot_settings(const std::wstring& ini_path, const ShotSettings& s);

// Annotations, in screenshot pixels.
struct Stroke {
  std::vector<PointF> pts;
  BrushType brush = BrushType::Round;
  bool marker = false, highlighter = false;  // flat-tipped marker strokes
  float size = 4;
  Rgb colour{};
  float opacity = 1.0f;
  bool operator==(const Stroke&) const = default;
};
struct Shape {
  ShapeKind kind = ShapeKind::Line;
  PointF a, b;
  LineStyle line = LineStyle::Solid;
  ArrowHead head = ArrowHead::Filled;
  float thickness = 4;
  Rgb colour{};
  float opacity = 1.0f;
  bool filled = false;
  bool operator==(const Shape&) const = default;
};
struct TextItem {
  PointF pos;  // top-left
  std::wstring text;
  std::wstring font;
  float size = 28;
  Rgb colour{};
  float opacity = 1.0f;
  bool bold = false, italic = false;
  float w = 0, h = 0;  // laid-out size, measured by the editor, for hit testing
  bool operator==(const TextItem&) const = default;
};
// One eraser drag: a circle `size` across swept along `pts` (one point: a single circle). It hides the ink of every
// item before it under that path, so the image underneath shows through; items after it are drawn as usual. The
// image itself is never changed.
struct EraseMark {
  std::vector<PointF> pts;
  float size = 24;
  bool operator==(const EraseMark&) const = default;
};
using ShotItem = std::variant<Stroke, Shape, TextItem, EraseMark>;

// The annotations with whole-document undo and redo (documents are small, so each step keeps a copy).
class ShotDoc {
 public:
  const std::vector<ShotItem>& items() const { return items_; }
  void add(ShotItem item);
  // A change made in several moves (the eraser's drag): begin, mutate items(), end. end() makes it one undo
  // step if anything changed, and forgets it otherwise.
  void begin_change();
  std::vector<ShotItem>& changing() { return items_; }
  void end_change();
  // Removes every item as one undo step. False, and no undo step, when there is nothing to remove.
  bool clear();
  bool undo();
  bool redo();
  bool can_undo() const { return !undo_.empty(); }
  bool can_redo() const { return !redo_.empty(); }

 private:
  std::vector<ShotItem> items_;
  std::vector<std::vector<ShotItem>> undo_, redo_;
  bool changing_ = false;
  std::vector<ShotItem> before_;
};

// Pointer smoothing: the next point eased from the last kept point toward the raw pointer. smooth 0 follows the
// pointer exactly; 1 trails it heavily.
PointF smooth_point(PointF last, PointF raw, float smooth);
// A point is kept only once it has moved at least `min_step` from the last one.
bool far_enough(PointF a, PointF b, float min_step);

// A smooth curve through the points: cubic Bezier segments (each start, control 1, control 2, end) from a
// Catmull-Rom spline.
struct Bezier {
  PointF p0, c1, c2, p1;
};
std::vector<Bezier> smooth_curve(const std::vector<PointF>& pts);

// A flat-nib (calligraphy) stroke as a closed outline: width varies with the stroke's direction against a 45 degree
// nib, from 25 % of `size` (along the nib) to all of it (across it).
std::vector<PointF> calligraphy_outline(const std::vector<PointF>& pts, float size);

// Arrowhead at `tip`, pointing away from `from`: a triangle (Filled), or the two barbs and the tip (Open, Thin).
std::vector<PointF> arrow_head(PointF from, PointF tip, float thickness, ArrowHead head);
// Where the shaft should stop so a filled head's point is exactly at the tip.
PointF shaft_end(PointF from, PointF tip, float thickness, ArrowHead head);

// Closed outline for the polygon shapes (Triangle, Diamond, Star) in the box a..b; empty for the others.
std::vector<PointF> shape_polygon(ShapeKind kind, PointF a, PointF b);
// Shift held: lines snap to 45 degrees, boxes become squares.
PointF constrain_shape(ShapeKind kind, PointF a, PointF b);

// Dash pattern in multiples of the line width (empty for solid).
std::vector<float> dash_pattern(LineStyle style);

// Distance from p to the segment a..b.
float segment_distance(PointF p, PointF a, PointF b);
// Whether a circle of radius r at c touches the item. Never for an EraseMark: it has no ink of its own.
bool item_hit(const ShotItem& item, PointF c, float r);
// The eraser's "whole items" mode at c with radius r: every item it touches goes. True if anything changed.
bool erase_items_at(std::vector<ShotItem>& items, PointF c, float r);
// The eraser's usual mode, one drag: begin_erase_mark adds a mark at c (`size` across) at the end of the items,
// extend_erase_mark carries the last mark on to c, and drop_idle_erase_mark removes the last mark again if it touches
// no ink, so a drag over nothing changes nothing.
void begin_erase_mark(std::vector<ShotItem>& items, PointF c, float size);
void extend_erase_mark(std::vector<ShotItem>& items, PointF c);
void drop_idle_erase_mark(std::vector<ShotItem>& items);
// Whether the mark at items[mark] passes over any item before it, anywhere along its path.
bool erase_mark_touches(const std::vector<ShotItem>& items, size_t mark);
// For each item, the index of the first EraseMark after it, or -1 if none (and for the marks themselves). Every mark
// from that one on hides part of the item.
std::vector<int> first_mark_after(const std::vector<ShotItem>& items);
// Whether anything but erase marks is there to draw.
bool has_ink(const std::vector<ShotItem>& items);

// Where the toolbar goes for a selection: centred under it if it fits on the selection's screen, else above it,
// else inside its bottom-right corner (a full-screen shot). `screen` is the monitor's area holding the selection.
RectI place_toolbar(RectI selection, RectI screen, int bar_w, int bar_h, int gap);
// Where an option menu opens for a toolbar: below it if it fits, else above it; left-aligned with the toolbar,
// moved in to stay on the screen.
RectI place_menu(RectI toolbar, RectI screen, int menu_w, int menu_h, int gap);
// The first of `options` that lies on `screen` and meets none of `avoid` (an empty rect avoids nothing; touching is
// not meeting); options[0] when none does. Live drawing keeps its toolbar, menus and tooltips off the REC bar with it.
RectI first_clear(std::initializer_list<RectI> options, std::initializer_list<RectI> avoid, RectI screen);
// Where the GIF editor's timeline goes for a toolbar placed by place_toolbar: on the other side of the selection
// (above it when the toolbar is below, and the other way round) if it fits, else inside the selection's top edge
// (bottom edge when the toolbar is above). Left-aligned with the toolbar.
RectI place_timeline(RectI selection, RectI screen, RectI toolbar, int w, int h, int gap);

}  // namespace javil
