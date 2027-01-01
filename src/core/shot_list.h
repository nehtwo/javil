#pragma once
// The screenshots and GIFs of javil's own in the save folder and its Screenshots folder. A ClipFile each, with no folder.
#include <string>
#include <string_view>
#include <vector>

#include "core/clip_list.h"

namespace javil {

std::wstring shots_dir(const std::wstring& save_dir);  // where new ones go: Screenshots under the save folder
bool is_shot(std::wstring_view name);                  // javil-*.png or javil-*.gif
bool is_gif(const ClipFile& f);

// Newest first, by scan_files' rules. Nothing else in those folders is listed, and a Screenshots that is a link is not followed.
std::vector<ClipFile> scan_shots(const std::wstring& save_dir, const std::vector<ClipFile>& before);

enum class ShotGroup { All, Pictures, Gifs };
std::vector<size_t> shots_of(const std::vector<ClipFile>& shots, ShotGroup g);

// Where the grid stands: its first row on screen, and the chosen picture within the group.
struct ShotPlace {
  ShotGroup group = ShotGroup::All;
  int top = 0, sel = 0;
  bool operator==(const ShotPlace&) const = default;
};
ShotPlace clamp_shots(ShotPlace p, const std::vector<ClipFile>& shots);
// The chosen one `delta` further, or the same when there is none there, scrolled into view.
ShotPlace move_shot(ShotPlace p, const std::vector<ClipFile>& shots, int delta);
// After the list changed: the same picture, or the next one still there. A grid at its top stays there.
ShotPlace keep_shots(ShotPlace p, const std::vector<ClipFile>& before, const std::vector<ClipFile>& now);

std::wstring shot_size_text(uint64_t bytes);  // 310 KB, 2.4 MB, 31 MB, 1.3 GB

}  // namespace javil
