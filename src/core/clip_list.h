#pragma once
// The clips in the save folder: every .mp4 in it and one folder down, grouped by game.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace javil {

struct ClipFile {
  std::wstring path, folder, name;     // folder: empty for the save folder itself
  uint64_t bytes = 0, written = 0;     // written: the last write, as a FILETIME
  bool operator==(const ClipFile&) const = default;
};

enum class ClipKind { All, Game, Desktop, Recording };
struct ClipGroup {
  ClipKind kind = ClipKind::All;
  std::wstring folder;  // a game's
  int count = 0;
  bool operator==(const ClipGroup&) const = default;
};

// A file in a folder is that game's; in the save folder itself a replay is DESKTOP and anything else a RECORDING.
ClipKind clip_kind(const ClipFile& c);
std::wstring clip_label(const ClipFile& c);  // the game, DESKTOP or RECORDING, in upper case

// Newest first. Folders that are links are not followed. A file somebody has open for writing, or that changed in the
// last second, is left out until a later scan. `before`, the last scan's result, saves opening the files it lists again.
std::vector<ClipFile> scan_clips(const std::wstring& dir, const std::vector<ClipFile>& before);

// ALL CLIPS, the games by name, DESKTOP, RECORDINGS. Empty ones are left out, but ALL CLIPS is always there.
std::vector<ClipGroup> clip_groups(const std::vector<ClipFile>& clips);
std::wstring clip_group_label(const ClipGroup& g);  // upper case
std::vector<size_t> clips_of(const std::vector<ClipFile>& clips, const ClipGroup& g);

// TODAY 21:14, YESTERDAY, 29 DEC, and 29 DEC 25 when it is 300 days or more away.
std::wstring clip_when(const SYSTEMTIME& local, const SYSTEMTIME& now);
std::wstring clip_length(int64_t ms);  // 0:42, 12:05, 1:02:05

}  // namespace javil
