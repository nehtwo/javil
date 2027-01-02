#pragma once
// The clips in the save folder: every .mp4 in it and one folder down, grouped by game. Then the sessions, in a list with
// them but after the last clip, and a group of their own.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace javil {

struct ClipFile {
  std::wstring path, folder, name;     // folder: empty for the save folder itself
  uint64_t bytes = 0, written = 0;     // written: the last write, as a FILETIME; a session's: when it began
  bool session = false;
  bool operator==(const ClipFile&) const = default;
};

enum class ClipKind { All, Game, Desktop, Recording, Session };
struct ClipGroup {
  ClipKind kind = ClipKind::All;
  std::wstring folder;  // a game's
  int count = 0;
  bool operator==(const ClipGroup&) const = default;
};

// A file in a folder is that game's; in the save folder itself a replay is DESKTOP and anything else a RECORDING.
ClipKind clip_kind(const ClipFile& c);
std::wstring clip_label(const ClipFile& c);  // the game, DESKTOP or RECORDING, in upper case

struct ClipFolder {
  std::wstring path, name;  // name: what its files get as ClipFile::folder
};
// The files in `folders` whose name is `wanted`, newest first. One that somebody has open for writing, or that changed in
// the last second, is left out until a later scan. `before`, the last scan's result, saves opening the files it lists again.
std::vector<ClipFile> scan_files(const std::vector<ClipFolder>& folders, const std::function<bool(std::wstring_view)>& wanted,
                                 const std::vector<ClipFile>& before, bool links = true);  // links: files that are links too

// Newest first. Folders that are links are not followed. A file somebody has open for writing, or that changed in the
// last second, is left out until a later scan. `before`, the last scan's result, saves opening the files it lists again.
std::vector<ClipFile> scan_clips(const std::wstring& dir, const std::vector<ClipFile>& before);

// The finished sessions in `root`, newest first.
std::vector<ClipFile> scan_sessions(const std::wstring& root);
size_t clip_count(const std::vector<ClipFile>& clips);  // without the sessions at its end

// ALL CLIPS, the games by name, DESKTOP, RECORDINGS, SESSIONS. Empty ones are left out, but ALL CLIPS is always there.
// A session is in the last one only.
std::vector<ClipGroup> clip_groups(const std::vector<ClipFile>& clips);
std::wstring clip_group_label(const ClipGroup& g);  // upper case
std::vector<size_t> clips_of(const std::vector<ClipFile>& clips, const ClipGroup& g);

// TODAY 21:14, YESTERDAY, 29 DEC, and 29 DEC 25 when it is 300 days or more away.
std::wstring clip_when(const SYSTEMTIME& local, const SYSTEMTIME& now);
std::wstring clip_length(int64_t ms);  // 0:42, 12:05, 1:02:05

// Where the lists stand. Tops are rows: of games, of RECENT CLIPS (a clip each) and of the grid (kClipCols clips each).
// `sel` counts within the chosen group, `recent_sel` from the newest clip.
struct ClipPlace {
  int group = 0, group_top = 0, recent_top = 0, recent_sel = 0, grid_top = 0, sel = 0;
  bool operator==(const ClipPlace&) const = default;
};
inline constexpr int kClipCols = 4, kClipGridRows = 4, kClipRecentRows = 4, kClipGroupRows = 24;  // on screen

// Within what there is to show, the tops and both selections.
ClipPlace clamp_place(ClipPlace p, const std::vector<ClipFile>& clips);
// Moves the grid's selection by `delta` clips, or stays when there is none there, and scrolls to keep it in view.
ClipPlace move_selection(ClipPlace p, const std::vector<ClipFile>& clips, int delta);
ClipPlace move_recent(ClipPlace p, const std::vector<ClipFile>& clips, int delta);
// The same clips and the same game after the list changed: a selected clip that is gone gives its place to the next one.
// A list at its top stays there, so a new clip shows.
ClipPlace keep_place(const ClipPlace& was, const std::vector<ClipFile>& before, const std::vector<ClipFile>& now);

// The tick boxes for a clip's sound tracks, of which the first is the mix of the others. Up to two tracks are one box for
// the mix: the other cannot make up what the mix has more.
struct TrackTick {
  std::wstring label;
  int track = 0;
  bool operator==(const TrackTick&) const = default;
};
std::vector<TrackTick> track_ticks(const std::vector<std::wstring>& names);

}  // namespace javil
