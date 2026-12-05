#pragma once
// The drawing tools' input handling, free of any window or graphics API: pointer and keyboard events in, a
// ShotDoc (and the stroke, shape or text being made) out. Shared by the screenshot editor and live drawing.
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "core/shot_model.h"

namespace javil {

// What the recording draws; immutable once handed over. `items` shares the document's items (and is the very same
// list, ItemList::same, until they change), so a snapshot costs no copy of them.
struct MarksSnapshot {
  ItemList items;
  std::optional<ShotItem> live;  // the stroke, shape or text being made
};

// The area an item's ink can cover (generously: line widths, caps, arrowheads, glyph overhang), in its own pixels.
// A TextItem not yet measured (w, h 0) gets a guess from its text and size.
RectI ink_bounds(const ShotItem& item);
// Where a layer showing `before` must be redrawn to show `after`; empty when they look the same. A stroke or eraser
// drag that grew by a few points, and a live stroke committed as it was drawn, cost only their ends.
RectI marks_changed(const MarksSnapshot& before, const MarksSnapshot& after);

class Annotator {
 public:
  // `set` is read at every press, so changed tool options apply from the next stroke on. `measure` lays out a
  // TextItem's w and h when its text is committed (the editor and live drawing pass measure_text).
  Annotator(ShotSettings& set, std::function<void(TextItem&)> measure);

  ShotTool tool() const { return tool_; }
  void set_tool(ShotTool t);  // commits text being typed first
  bool busy() const { return drawing_ || shaping_ || erasing_; }  // a stroke, shape or eraser drag is under way
  bool typing() const { return typing_; }

  // True if a tool started (Text: typing starts, after committing any text already typed). Pressing while a drag
  // is under way first ends that drag as release(p) would.
  bool press(PointF p);
  // True if anything visible changed. Strokes are smoothed and thinned as they go; shift snaps a shape.
  bool move(PointF p, bool shift);
  // Finishes the stroke, shape (dropped when dragged under 3 px) or eraser drag. True if anything visible changed.
  bool release(PointF p);

  // Typing: '\b' deletes, '\r' adds a line break, other control characters are ignored. False when not typing.
  bool type(wchar_t c);
  // '\r' is dropped. False when not typing.
  bool paste(std::wstring_view text);
  // Adds non-empty text to the document; ends typing either way. True if typing ended.
  bool commit_text();
  // Ends typing without adding the text. True if typing ended.
  bool drop_text();

  // Undo while typing drops the text being typed instead.
  bool undo();
  bool redo();   // commits text first
  bool clear();  // commits text first, then removes every item as one undo step
  void add(ShotItem item);  // adds an item to the document as one undo step
  // The text being typed takes the current Text settings.
  void sync_text_style();

  const ShotDoc& doc() const { return doc_; }
  std::optional<ShotItem> live() const;  // the live stroke, shape or text, if any
  MarksSnapshot snapshot() const;
  uint64_t version() const { return version_; }  // bumps on every visible change
  // True once after a keystroke that should restart the caret blink (typing, pasting, starting to type).
  bool caret_reset();

 private:
  void bump() { ++version_; }

  ShotSettings& set_;
  std::function<void(TextItem&)> measure_;
  ShotDoc doc_;
  ShotTool tool_ = ShotTool::None;
  bool drawing_ = false, shaping_ = false, erasing_ = false, typing_ = false;
  Stroke live_stroke_;
  PointF last_;  // the smoothed point the live stroke is eased from
  Shape live_shape_;
  TextItem live_text_;
  uint64_t version_ = 0;
  bool caret_reset_ = false;
};

}  // namespace javil
