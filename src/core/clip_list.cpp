#include "core/clip_list.h"

#include <algorithm>
#include <cwchar>
#include <unordered_map>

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
  const HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
  if (h == INVALID_HANDLE_VALUE) return;
  do f(fd);
  while (FindNextFileW(h, &fd));
  FindClose(h);
}

int64_t day_of(SYSTEMTIME t) {
  t.wHour = t.wMinute = t.wSecond = t.wMilliseconds = 0;
  FILETIME f{};
  SystemTimeToFileTime(&t, &f);
  return int64_t(ticks(f) / kDay);
}

}  // namespace

ClipKind clip_kind(const ClipFile& c) {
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
  return k == ClipKind::Game ? upper(c.folder) : k == ClipKind::Desktop ? L"DESKTOP" : L"RECORDING";
}

std::vector<ClipFile> scan_clips(const std::wstring& dir, const std::vector<ClipFile>& before) {
  std::vector<ClipFile> clips;
  if (dir.empty()) return clips;
  std::unordered_map<std::wstring_view, const ClipFile*> known;
  for (const ClipFile& c : before) known.emplace(c.path, &c);
  FILETIME f;
  GetSystemTimeAsFileTime(&f);
  const uint64_t now = ticks(f);
  std::vector<std::wstring> folders;
  auto take = [&](const std::wstring& in, const std::wstring& folder, const WIN32_FIND_DATAW& fd) {
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !is_mp4(fd.cFileName)) return;
    ClipFile c{in + L"\\" + fd.cFileName, folder, fd.cFileName, uint64_t(fd.nFileSizeHigh) << 32 | fd.nFileSizeLow,
               ticks(fd.ftLastWriteTime)};
    const auto was = known.find(c.path);
    if (was == known.end() || !(*was->second == c)) {
      if (c.written <= now && now - c.written < kSettled) return;
      if (being_written(c.path)) return;
    }
    clips.push_back(std::move(c));
  };
  each_entry(dir, [&](const WIN32_FIND_DATAW& fd) {
    const std::wstring_view name = fd.cFileName;
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        name != L"." && name != L"..")
      folders.emplace_back(name);
    take(dir, L"", fd);
  });
  for (const std::wstring& folder : folders)
    each_entry(dir + L"\\" + folder, [&](const WIN32_FIND_DATAW& fd) { take(dir + L"\\" + folder, folder, fd); });
  std::sort(clips.begin(), clips.end(), [](const ClipFile& a, const ClipFile& b) {
    return a.written != b.written ? a.written > b.written : a.path > b.path;
  });
  return clips;
}

std::vector<ClipGroup> clip_groups(const std::vector<ClipFile>& clips) {
  std::vector<ClipGroup> games;
  ClipGroup desktop{ClipKind::Desktop, L"", 0}, recordings{ClipKind::Recording, L"", 0};
  for (const ClipFile& c : clips) {
    const ClipKind k = clip_kind(c);
    if (k != ClipKind::Game) {
      ++(k == ClipKind::Desktop ? desktop : recordings).count;
      continue;
    }
    auto g = std::find_if(games.begin(), games.end(), [&](const ClipGroup& x) { return x.folder == c.folder; });
    if (g == games.end()) g = games.insert(g, {ClipKind::Game, c.folder, 0});
    ++g->count;
  }
  std::sort(games.begin(), games.end(),
            [](const ClipGroup& a, const ClipGroup& b) { return compare(a.folder, b.folder) < 0; });
  games.insert(games.begin(), {ClipKind::All, L"", int(clips.size())});
  if (desktop.count) games.push_back(desktop);
  if (recordings.count) games.push_back(recordings);
  return games;
}

std::wstring clip_group_label(const ClipGroup& g) {
  switch (g.kind) {
    case ClipKind::All: return L"ALL CLIPS";
    case ClipKind::Desktop: return L"DESKTOP";
    case ClipKind::Recording: return L"RECORDINGS";
    case ClipKind::Game: break;
  }
  return upper(g.folder);
}

std::vector<size_t> clips_of(const std::vector<ClipFile>& clips, const ClipGroup& g) {
  std::vector<size_t> v;
  for (size_t i = 0; i < clips.size(); ++i)
    if (g.kind == ClipKind::All || (clip_kind(clips[i]) == g.kind && clips[i].folder == g.folder)) v.push_back(i);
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

}  // namespace javil
