#pragma once
// The clips as the Settings window shows them: RECENT CLIPS, the CLIPS tab's grid, and a clip that is open. Painting and
// what a place on them means; clips_pane.h moves them.
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "clips/clip_pictures.h"
#include "core/clip_list.h"
#include "core/panel_ctl.h"

namespace javil::panel {

struct View;
struct PaintKit;

struct OpenClip {
  ClipFile file;
  ClipFacts facts;
  bool known = false;  // `facts` have been read
  std::shared_ptr<const ClipFrame> picture;
  bool playing = false;
  int64_t at_ms = 0;
  std::vector<TrackTick> ticks;
  std::vector<bool> on, silent;  // by sound track
  std::wstring note;             // in the picture's place, when there is none to show
};

struct ClipsView {
  std::vector<ClipFile> clips;  // newest first
  std::vector<ClipGroup> groups{{}};
  std::vector<size_t> members;  // of the chosen group, in `clips`
  ClipPlace at;
  bool scanned = false;  // the folder has been looked at, so no clips means none
  SYSTEMTIME now{};
  std::array<std::shared_ptr<const ClipPictures::Entry>, kRecentClips> recent;  // null: being read
  std::array<std::shared_ptr<const ClipPictures::Entry>, kGridCells> cell;
  OpenClip open;  // while View::shown.open
  // The clip that plays under the mouse in the grid.
  int playing_cell = -1;
  std::shared_ptr<const ClipFrame> playing;
  int64_t playing_ms = 0;
  bool sure = false;  // DELETE, or the Delete key in the grid, waits for its second press
  std::wstring warning;  // on the top line: why a clip was not deleted
};

// What of `v.clips` is on screen, from the lists and `at`: sets groups, members, shown and the layout.
void show_clips(View& v);
const ClipFile* recent_clip(const View& v, int row);  // null: no such row
const ClipFile* grid_clip(const View& v, int cell);

void paint_clips(const PaintKit& k);
RectI clip_focus_rect(const View& v, int ctl);  // empty for the other controls

void sample_clips(View& v, float scale);  // made-up clips, for --render-settings --sample

}  // namespace javil::panel
