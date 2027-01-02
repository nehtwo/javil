#include "core/clip_list.h"

#include <algorithm>
#include <cwchar>
#include <numeric>
#include <unordered_map>

#include "core/format.h"
#include "core/session_files.h"

namespace javil {
namespace {

constexpr uint64_t kSecond = 10'000'000, kDay = 24 * 60 * 60 * kSecond;  // FILETIME units
constexpr uint64_t kSettled = kSecond;  // a file this fresh may still be about to get its track names
constexpr int64_t kYearDays = 300;

std::wstring upper(std::wstring s) {
  CharUpperBuffW(s.data(), DWORD(s.size()));
  return s;
}
uint64_t ticks(FILETIME t) { return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; }
int compare(const std::wstring& a, const std::wstring& b) {
  return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) - CSTR_EQUAL;
}

bool is_mp4(std::wstring_view name) {
  return name.size() > 4 && CompareStringOrdinal(name.data() + name.size() - 4, 4, L".mp4", 4, TRUE) == CSTR_EQUAL;
}

// Opened only for a moment, and without letting anybody write: that fails while somebody has it open for writing.
bool being_written(const std::wstring& path) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return true;
  CloseHandle(h);
  return false;
}

template <class F>
void each_entry(const std::wstring& dir, F&& f) {
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileExW(join_path(dir, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
  if (h == INVALID_HANDLE_VALUE) return;
  do f(fd);
  while (FindNextFileW(h, &fd));
  FindClose(h);
}

bool newer(const ClipFile& a, const ClipFile& b) { return a.written != b.written ? a.written > b.written : a.path > b.path; }

int64_t day_of(SYSTEMTIME t) {
  t.wHour = t.wMinute = t.wSecond = t.wMilliseconds = 0;
  FILETIME f{};
  SystemTimeToFileTime(&t, &f);
  return int64_t(ticks(f) / kDay);
}

}  // namespace

ClipKind clip_kind(const ClipFile& c) {
  if (c.session) return ClipKind::Session;
  if (!c.folder.empty()) return ClipKind::Game;
  const std::wstring name = upper(c.name);
  constexpr std::wstring_view kTag = L" REPLAY";
  const size_t at = name.rfind(kTag);
  if (at == std::wstring::npos) return ClipKind::Recording;
  const wchar_t next = name[std::min(at + kTag.size(), name.size() - 1)];
  return next == L'.' || next == L'_' || next == L' ' ? ClipKind::Desktop : ClipKind::Recording;
}

std::wstring clip_label(const ClipFile& c) {
  const ClipKind k = clip_kind(c);
  return k == ClipKind::Game || k == ClipKind::Session ? upper(c.folder) : k == ClipKind::Desktop ? L"DESKTOP" : L"RECORDING";
}

std::vector<ClipFile> scan_files(const std::vector<ClipFolder>& folders, const std::function<bool(std::wstring_view)>& wanted,
                                 const std::vector<ClipFile>& before, bool links) {
  std::vector<ClipFile> files;
  std::unordered_map<std::wstring_view, const ClipFile*> known;
  for (const ClipFile& c : before) known.emplace(c.path, &c);
  FILETIME f;
  GetSystemTimeAsFileTime(&f);
  const uint64_t now = ticks(f);
  for (const ClipFolder& in : folders)
    each_entry(in.path, [&](const WIN32_FIND_DATAW& fd) {
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wanted(fd.cFileName)) return;
      if (!links && (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK) return;
      ClipFile c{join_path(in.path, fd.cFileName), in.name, fd.cFileName, uint64_t(fd.nFileSizeHigh) << 32 | fd.nFileSizeLow,
                 ticks(fd.ftLastWriteTime)};
      const auto was = known.find(c.path);
      if (was == known.end() || !(*was->second == c)) {
        if (c.written <= now && now - c.written < kSettled) return;
        if (being_written(c.path)) return;
      }
      files.push_back(std::move(c));
    });
  std::sort(files.begin(), files.end(), newer);
  return files;
}

std::vector<ClipFile> scan_clips(const std::wstring& dir, const std::vector<ClipFile>& before) {
  if (dir.empty()) return {};
  std::vector<ClipFolder> folders{{dir, L""}};
  each_entry(dir, [&](const WIN32_FIND_DATAW& fd) {
    const std::wstring_view name = fd.cFileName;
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        name != L"." && name != L"..")
      folders.push_back({join_path(dir, fd.cFileName), fd.cFileName});
  });
  return scan_files(folders, is_mp4, before);
}

std::vector<ClipFile> scan_sessions(const std::wstring& root) {
  std::vector<ClipFile> v;
  for (SessionFile& s : find_sessions(root)) {
    SYSTEMTIME utc{};
    FILETIME began{};
    TzSpecificLocalTimeToSystemTime(nullptr, &s.start, &utc);
    SystemTimeToFileTime(&utc, &began);
    const std::wstring name = s.path.substr(s.path.find_last_of(L'\\') + 1);
    v.push_back({std::move(s.path), std::move(s.game), name, s.bytes, ticks(began), true});
  }
  std::sort(v.begin(), v.end(), newer);
  return v;
}

size_t clip_count(const std::vector<ClipFile>& clips) {
  return size_t(std::partition_point(clips.begin(), clips.end(), [](const ClipFile& c) { return !c.session; }) - clips.begin());
}

std::vector<ClipGroup> clip_groups(const std::vector<ClipFile>& clips) {
  std::vector<ClipGroup> games;
  ClipGroup desktop{ClipKind::Desktop, L"", 0}, recordings{ClipKind::Recording, L"", 0}, sessions{ClipKind::Session, L"", 0};
  for (const ClipFile& c : clips) {
    const ClipKind k = clip_kind(c);
    if (k != ClipKind::Game) {
      ++(k == ClipKind::Desktop ? desktop : k == ClipKind::Session ? sessions : recordings).count;
      continue;
    }
    auto g = std::find_if(games.begin(), games.end(), [&](const ClipGroup& x) { return x.folder == c.folder; });
    if (g == games.end()) g = games.insert(g, {ClipKind::Game, c.folder, 0});
    ++g->count;
  }
  std::sort(games.begin(), games.end(),
            [](const ClipGroup& a, const ClipGroup& b) { return compare(a.folder, b.folder) < 0; });
  games.insert(games.begin(), {ClipKind::All, L"", int(clip_count(clips))});
  if (desktop.count) games.push_back(desktop);
  if (recordings.count) games.push_back(recordings);
  if (sessions.count) games.push_back(sessions);
  return games;
}

std::wstring clip_group_label(const ClipGroup& g) {
  switch (g.kind) {
    case ClipKind::All: return L"ALL CLIPS";
    case ClipKind::Desktop: return L"DESKTOP";
    case ClipKind::Recording: return L"RECORDINGS";
    case ClipKind::Session: return L"SESSIONS";
    case ClipKind::Game: break;
  }
  return upper(g.folder);
}

std::vector<size_t> clips_of(const std::vector<ClipFile>& clips, const ClipGroup& g) {
  std::vector<size_t> v;
  for (size_t i = 0; i < clips.size(); ++i)
    if (const ClipKind k = clip_kind(clips[i]); k == ClipKind::Session || g.kind == ClipKind::Session ? k == g.kind
                                                : g.kind == ClipKind::All || (k == g.kind && clips[i].folder == g.folder))
      v.push_back(i);
  return v;
}

std::wstring clip_when(const SYSTEMTIME& local, const SYSTEMTIME& now) {
  constexpr const wchar_t* kMonths[] = {L"JAN", L"FEB", L"MAR", L"APR", L"MAY", L"JUN",
                                        L"JUL", L"AUG", L"SEP", L"OCT", L"NOV", L"DEC"};
  const int64_t ago = day_of(now) - day_of(local);
  wchar_t b[32];
  if (ago == 0) {
    swprintf_s(b, L"TODAY %02d:%02d", local.wHour, local.wMinute);
    return b;
  }
  if (ago == 1) return L"YESTERDAY";
  const wchar_t* month = kMonths[std::clamp<int>(local.wMonth, 1, 12) - 1];
  if (ago > -kYearDays && ago < kYearDays) swprintf_s(b, L"%d %s", local.wDay, month);
  else swprintf_s(b, L"%d %s %02d", local.wDay, month, local.wYear % 100);
  return b;
}

std::wstring clip_length(int64_t ms) {
  const long long s = std::max<int64_t>(ms, 0) / 1000;
  wchar_t b[32];
  if (s >= 3600) swprintf_s(b, L"%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
  else swprintf_s(b, L"%lld:%02lld", s / 60, s % 60);
  return b;
}

namespace {

// The group `p` has chosen, as indexes into `clips`. Empty for a group that is not there.
std::vector<size_t> members(const std::vector<ClipFile>& clips, int group) {
  const std::vector<ClipGroup> groups = clip_groups(clips);
  return group >= 0 && group < int(groups.size()) ? clips_of(clips, groups[size_t(group)]) : std::vector<size_t>{};
}

int clamp_top(int top, int count, int rows) { return std::clamp(top, 0, std::max(0, count - rows)); }
int into_view(int top, int at, int rows) { return std::clamp(top, at - rows + 1, at); }

// The place in `now` of entry `i` of `was`, or of the first one after it that is still there; else the last. 0 when either is empty.
int follow(const std::vector<ClipFile>& before, const std::vector<size_t>& was, int i,
           const std::vector<ClipFile>& after, const std::vector<size_t>& now) {
  if (was.empty()) return 0;
  std::unordered_map<std::wstring_view, int> at;
  for (size_t k = 0; k < now.size(); ++k) at.emplace(after[now[k]].path, int(k));
  for (size_t k = size_t(std::max(i, 0)); k < was.size(); ++k)
    if (const auto it = at.find(before[was[k]].path); it != at.end()) return it->second;
  return std::max(0, int(now.size()) - 1);
}

}  // namespace

ClipPlace clamp_place(ClipPlace p, const std::vector<ClipFile>& clips) {
  const int groups = int(clip_groups(clips).size());
  p.group = std::clamp(p.group, 0, groups - 1);
  const int all = int(clip_count(clips)), shown = int(members(clips, p.group).size());
  p.group_top = clamp_top(p.group_top, groups, kClipGroupRows);
  p.recent_top = clamp_top(p.recent_top, all, kClipRecentRows);
  p.grid_top = clamp_top(p.grid_top, (shown + kClipCols - 1) / kClipCols, kClipGridRows);
  p.recent_sel = std::clamp(p.recent_sel, 0, std::max(0, all - 1));
  p.sel = std::clamp(p.sel, 0, std::max(0, shown - 1));
  return p;
}

ClipPlace move_selection(ClipPlace p, const std::vector<ClipFile>& clips, int delta) {
  const int to = p.sel + delta;
  if (to < 0 || to >= int(members(clips, p.group).size())) return p;
  p.sel = to;
  p.grid_top = into_view(p.grid_top, to / kClipCols, kClipGridRows);
  return clamp_place(p, clips);
}

ClipPlace move_recent(ClipPlace p, const std::vector<ClipFile>& clips, int delta) {
  p.recent_sel = std::clamp(p.recent_sel + delta, 0, std::max(0, int(clip_count(clips)) - 1));
  p.recent_top = into_view(p.recent_top, p.recent_sel, kClipRecentRows);
  return clamp_place(p, clips);
}

ClipPlace keep_place(const ClipPlace& was, const std::vector<ClipFile>& before, const std::vector<ClipFile>& now) {
  ClipPlace p = was;
  const std::vector<ClipGroup> old_groups = clip_groups(before), groups = clip_groups(now);
  auto same = [&](int i) {  // a group's place now, or -1
    if (i < 0 || i >= int(old_groups.size())) return -1;
    const ClipGroup& g = old_groups[size_t(i)];
    for (size_t k = 0; k < groups.size(); ++k)
      if (groups[k].kind == g.kind && groups[k].folder == g.folder) return int(k);
    return -1;
  };
  if (p.group_top > 0) p.group_top = std::max(0, same(p.group_top));
  p.group = same(was.group);
  if (p.group < 0) {
    p.group = p.sel = p.grid_top = 0;
  } else {
    const std::vector<size_t> old_shown = members(before, was.group), shown = members(now, p.group);
    p.sel = follow(before, old_shown, was.sel, now, shown);
    if (was.grid_top > 0) p.grid_top = follow(before, old_shown, was.grid_top * kClipCols, now, shown) / kClipCols;
  }
  std::vector<size_t> old_all(clip_count(before)), all(clip_count(now));
  std::iota(old_all.begin(), old_all.end(), size_t(0));
  std::iota(all.begin(), all.end(), size_t(0));
  p.recent_sel = follow(before, old_all, was.recent_sel, now, all);
  if (was.recent_top > 0) p.recent_top = follow(before, old_all, was.recent_top, now, all);
  return clamp_place(p, now);
}

std::vector<TrackTick> track_ticks(const std::vector<std::wstring>& names) {
  constexpr size_t kMost = 9, kLongest = 16;
  if (names.empty()) return {};
  if (names.size() <= 2) return {{L"ONE SOUND TRACK", 0}};
  struct Known {
    const wchar_t *name, *label;
    int place;
  };
  constexpr Known kKnown[] = {{L"GAME", L"GAME", 0},       {L"RECORDED WINDOW", L"RECORDED WINDOW", 0},
                              {L"MIC", L"MICROPHONE", 1},  {L"DISCORD", L"DISCORD", 2},
                              {L"BROWSER", L"BROWSER", 3}, {L"SYSTEM", L"SYSTEM", 5},
                              {L"OTHER", L"OTHER", 6}};
  std::vector<std::pair<int, TrackTick>> v;
  for (size_t i = 1; i < names.size(); ++i) {
    std::wstring label = upper(names[i]);
    if (label.size() > 4 && label.ends_with(L".EXE")) label.resize(label.size() - 4);
    int place = 4;  // a program
    for (const Known& k : kKnown)
      if (label == k.name) {
        label = k.label;
        place = k.place;
        break;
      }
    label.resize(std::min(label.size(), kLongest));
    v.push_back({place, {std::move(label), int(i)}});
  }
  std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  v.resize(std::min(v.size(), kMost));
  std::vector<TrackTick> ticks;
  for (auto& t : v) ticks.push_back(std::move(t.second));
  return ticks;
}

}  // namespace javil
