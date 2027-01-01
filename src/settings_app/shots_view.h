#pragma once
// SCREENSHOTS in the Settings window: the grid, and one that is open. Painting; shots_pane.h moves them.
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "clips/clip_pictures.h"
#include "core/panel_ctl.h"
#include "core/shot_list.h"

namespace javil::panel {

struct View;
struct PaintKit;

struct ShotsView {
  std::vector<ClipFile> files;  // newest first
  std::vector<size_t> members;  // of the chosen group, in `files`
  ShotPlace at;
  bool scanned = false;  // the folders have been looked at, so none means none
  SYSTEMTIME now{};
  std::array<std::shared_ptr<const ClipPictures::Entry>, kGridCells> cell;  // null: being read
  // While View::shown.shot
  ClipFile open;
  std::shared_ptr<const ClipPictures::Entry> large;  // null: being read
  std::shared_ptr<const ClipFrame> playing;          // a GIF's picture now
  bool sure = false;     // DELETE waits for its second press
  std::wstring warning;  // on the top line: why one was not deleted, or that it is copied
};

// What of `v.shots` is on screen, from the list and `at`: sets members, shown and the layout.
void show_shots(View& v);
const ClipFile* grid_shot(const View& v, int cell);  // null: no such cell
void paint_shots(const PaintKit& k);
RectI shot_focus_rect(const View& v, int ctl);  // empty for the other controls

void sample_shots(View& v, float scale);  // made-up ones, for --render-settings --sample

}  // namespace javil::panel
