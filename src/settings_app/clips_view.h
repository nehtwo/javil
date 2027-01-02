#pragma once
// The clips as the Settings window shows them: RECENT CLIPS, the CLIPS tab's grid, and a clip that is open. Painting and
// what a place on them means; clips_pane.h moves them.
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "clips/clip_pictures.h"
#include "clips/export_watch.h"
#include "core/clip_edit.h"
#include "core/clip_list.h"
#include "core/panel_ctl.h"

namespace javil::panel {

struct View;
struct Metrics;
struct PaintKit;

struct OpenClip {
  ClipFile file;
  ClipFacts facts;
  bool known = false;  // `facts` have been read
  std::shared_ptr<const ClipFrame> picture;
  bool playing = false;
  int64_t at_ms = 0;
  BarRange bar;  // what the bar shows of it
  std::vector<TrackTick> ticks;
  std::vector<bool> silent;  // by sound track
  ClipShape shape;           // once known
  ClipEdits edits;
  std::optional<ClipEdits> saved;  // as they were when they were last saved
  std::wstring note;             // in the picture's place, when there is none to show
};

struct ClipsView {
  std::vector<ClipFile> clips;  // newest first
  std::vector<ClipGroup> groups{{}};
  std::vector<size_t> members;  // of the chosen group, in `clips`
  ClipPlace at;
  bool scanned = false;  // the folder has been looked at, so no clips means none
  std::optional<uint64_t> free_bytes;  // on its drive
  SYSTEMTIME now{};
  std::array<std::shared_ptr<const ClipPictures::Entry>, kRecentClips> recent;  // null: being read
  std::array<std::shared_ptr<const ClipPictures::Entry>, kGridCells> cell;
  OpenClip open;  // while View::shown.open
  // The clip that plays under the mouse in the grid.
  int playing_cell = -1;
  std::shared_ptr<const ClipFrame> playing;
  int64_t playing_ms = 0;
  bool sure = false;  // DELETE, or the Delete key in the grid, waits for its second press
  bool leaving = false;  // the same, when edits are not saved
  std::wstring warning;  // on the top line: that question, or why a clip was not deleted
  ExportNow save;        // the clip being saved, or how the last one ended until something else is edited
};

// What of `v.clips` is on screen, from the lists and `at`: sets groups, members, shown and the layout.
void show_clips(View& v);
const ClipFile* recent_clip(const View& v, int row);  // null: no such row
const ClipFile* grid_clip(const View& v, int cell);

bool can_save(const ClipsView& c);  // SAVE NEW CLIP does something
bool share_fits(const OpenClip& o);  // UNDER 20 MB can be chosen
RectI picture_rect(const View& v, const Metrics& m);  // the open clip's picture, in physical px
void paint_clips(const PaintKit& k);
// The lists of the last clip's tools.
std::vector<std::wstring> crop_names();
std::vector<std::wstring> size_names();
std::vector<std::wstring> sound_rows(const OpenClip& o);  // ticked or not
RectI clip_focus_rect(const View& v, int ctl);  // empty for the other controls

ClipFrame sample_scene(int n, Size size);  // a made-up picture, another for each `n`
void sample_clips(View& v, float scale);  // made-up clips, for --render-settings --sample
void sample_sessions(View& v);            // after those: sessions, of which the grid shows the group

}  // namespace javil::panel
