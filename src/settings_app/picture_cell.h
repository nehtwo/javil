#pragma once
// What the grids of clips and of screenshots share: a picture with its lines, a group in the list beside them.
#include <string>
#include <string_view>

#include "clips/clip_pictures.h"
#include "settings_app/panel_painter.h"

namespace javil::panel {

std::wstring when_of(const ClipFile& c, const SYSTEMTIME& now);  // TODAY 21:14
// Where a w x h picture goes in `r`: as large as fits, in the middle. A few pixels short of an edge reach it.
RectI fitted(RectI r, int w, int h);
// `slot`: Gfx::video_frame's. Without `enlarge` a smaller picture keeps its size.
void picture(const PaintKit& k, int slot, RectI d, const ClipFrame& f, bool enlarge = true);
void centred(const PaintKit& k, std::wstring_view s, RectI d);
// A line with `left` cut short where `right` needs the room.
void pair_line(const PaintKit& k, const std::wstring& left, const std::wstring& right, RectI d, Ink c);
void group_row(const PaintKit& k, RectI d, const std::wstring& name, int count, bool chosen, bool hover, bool focus);

struct PictureCell {
  const ClipPictures::Entry* entry = nullptr;  // null: being read
  std::wstring top_left, top_right, left, right;
  bool selected = false, hover = false, focus = false, sure = false, enlarge = true;
  int del = 0;  // DELETE: 0 hidden, 1 shown, 2 under the mouse
  const ClipFrame* playing = nullptr;
  int64_t playing_ms = 0;
};
void paint_cell(const PaintKit& k, const ClipRects& r, int slot, const PictureCell& c);

}  // namespace javil::panel
