#include <windows.h>

#include <string>
#include <vector>

#include "check.h"
#include "core/clip_list.h"

using namespace javil;

namespace {

ClipFile clip(const wchar_t* folder, const wchar_t* name) { return {L"", folder, name}; }

// Writes a small file, last changed `age_s` seconds ago.
void put(const std::wstring& path, int age_s = 60) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  DWORD n = 0;
  WriteFile(h, "clip", 4, &n, nullptr);
  FILETIME t;
  GetSystemTimeAsFileTime(&t);
  ULARGE_INTEGER u{{t.dwLowDateTime, t.dwHighDateTime}};
  u.QuadPart -= uint64_t(age_s) * 10'000'000;
  t = {u.LowPart, u.HighPart};
  SetFileTime(h, nullptr, nullptr, &t);
  CloseHandle(h);
}
bool lists(const std::vector<ClipFile>& v, const wchar_t* name) {
  for (const ClipFile& c : v)
    if (c.name == name) return true;
  return false;
}
struct Folder {  // a new one, removed with everything in it
  std::wstring dir;
  explicit Folder(const wchar_t* name) : dir(javil_test::tmp_path(name)) { CreateDirectoryW(dir.c_str(), nullptr); }
  ~Folder() { empty(dir); }
  static void empty(const std::wstring& d) {
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      do {
        const std::wstring name = fd.cFileName, path = d + L"\\" + name;
        if (name == L"." || name == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(path.c_str());
        else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) empty(path);
        else DeleteFileW(path.c_str());
      } while (FindNextFileW(h, &fd));
      FindClose(h);
    }
    RemoveDirectoryW(d.c_str());
  }
};

}  // namespace

TEST(clip_kind_by_place_and_name) {
  CHECK(clip_kind(clip(L"Fortnite", L"javil_x replay.mp4")) == ClipKind::Game);
  CHECK(clip_kind(clip(L"Fortnite", L"holiday.mp4")) == ClipKind::Game);
  CHECK(clip_kind(clip(L"", L"javil_x replay.mp4")) == ClipKind::Desktop);
  CHECK(clip_kind(clip(L"", L"javil_x replay_2.mp4")) == ClipKind::Desktop);
  CHECK(clip_kind(clip(L"", L"JAVIL_x Replay.MP4")) == ClipKind::Desktop);
  CHECK(clip_kind(clip(L"", L"javil_x replay edit 2.mp4")) == ClipKind::Desktop);
  CHECK(clip_kind(clip(L"", L"javil_x.mp4")) == ClipKind::Recording);
  CHECK(clip_kind(clip(L"", L"my replays.mp4")) == ClipKind::Recording);
  CHECK(clip_kind(clip(L"", L"holiday.mp4")) == ClipKind::Recording);
  CHECK(clip_label(clip(L"Fortnite", L"a.mp4")) == L"FORTNITE");
  CHECK(clip_label(clip(L"Spiel\u00fc", L"a.mp4")) == L"SPIEL\u00dc");
  CHECK(clip_label(clip(L"", L"javil_x replay.mp4")) == L"DESKTOP");
  CHECK(clip_label(clip(L"", L"a.mp4")) == L"RECORDING");
}

TEST(clip_groups_order) {
  const std::vector<ClipFile> c{clip(L"Zed", L"a.mp4"), clip(L"", L"b.mp4"), clip(L"abc", L"c.mp4"),
                                clip(L"Zed", L"d.mp4")};
  const auto g = clip_groups(c);
  CHECK_EQ(g.size(), size_t(4));
  CHECK(g[0] == (ClipGroup{ClipKind::All, L"", 4}));
  CHECK(g[1] == (ClipGroup{ClipKind::Game, L"abc", 1}));
  CHECK(g[2] == (ClipGroup{ClipKind::Game, L"Zed", 2}));
  CHECK(g[3] == (ClipGroup{ClipKind::Recording, L"", 1}));
  CHECK(clips_of(c, g[0]) == (std::vector<size_t>{0, 1, 2, 3}));
  CHECK(clips_of(c, g[2]) == (std::vector<size_t>{0, 3}));
  CHECK(clips_of(c, g[3]) == (std::vector<size_t>{1}));
  CHECK(clip_group_label(g[0]) == L"ALL CLIPS");
  CHECK(clip_group_label(g[2]) == L"ZED");
  CHECK(clip_group_label(g[3]) == L"RECORDINGS");
  CHECK_EQ(clip_groups({}).size(), size_t(1));
}

TEST(clip_when_texts) {
  const SYSTEMTIME now{2027, 1, 5, 1, 0, 30};
  CHECK(clip_when({2027, 1, 5, 1, 0, 5}, now) == L"TODAY 00:05");
  CHECK(clip_when({2026, 12, 4, 31, 23, 59}, now) == L"YESTERDAY");
  CHECK(clip_when({2026, 12, 2, 29, 9, 0}, now) == L"29 DEC");
  CHECK(clip_when({2025, 12, 1, 29, 9, 0}, now) == L"29 DEC 25");
  CHECK(clip_when({2027, 1, 6, 2, 9, 0}, now) == L"2 JAN");  // a clock that was wrong
}

TEST(clip_length_texts) {
  CHECK(clip_length(0) == L"0:00");
  CHECK(clip_length(42'900) == L"0:42");
  CHECK(clip_length(725'000) == L"12:05");
  CHECK(clip_length(3'725'000) == L"1:02:05");
  CHECK(clip_length(-5) == L"0:00");
}

TEST(scan_clips_finds) {
  Folder f(L"clips_find"), away(L"clips_away");
  const std::wstring game = f.dir + L"\\Game", deep = game + L"\\Deeper", link = f.dir + L"\\Link";
  CreateDirectoryW(game.c_str(), nullptr);
  CreateDirectoryW(deep.c_str(), nullptr);
  put(away.dir + L"\\linked.mp4");
  CHECK_EQ(_wsystem((L"mklink /J \"" + link + L"\" \"" + away.dir + L"\" >nul").c_str()), 0);
  put(f.dir + L"\\a.mp4");
  put(f.dir + L"\\b.MP4");
  put(game + L"\\c.mp4");
  put(deep + L"\\d.mp4");
  for (const wchar_t* no : {L"\\e.mp4.part", L"\\f.png", L"\\g.gif", L"\\h.mp4x"}) put(f.dir + no);
  const auto v = scan_clips(f.dir, {});
  CHECK_EQ(v.size(), size_t(3));
  CHECK(lists(v, L"a.mp4") && lists(v, L"b.MP4") && lists(v, L"c.mp4"));
  for (const ClipFile& c : v) {
    CHECK_EQ(c.bytes, uint64_t(4));
    CHECK(c.folder == (c.name == L"c.mp4" ? L"Game" : L""));
    CHECK(c.path == (c.folder.empty() ? f.dir : game) + L"\\" + c.name);
  }
}

TEST(scan_clips_newest_first) {
  Folder f(L"clips_order");
  put(f.dir + L"\\old.mp4", 500);
  put(f.dir + L"\\new.mp4", 50);
  put(f.dir + L"\\mid.mp4", 100);
  auto v = scan_clips(f.dir, {});
  CHECK_EQ(v.size(), size_t(3));
  CHECK(v[0].name == L"new.mp4" && v[1].name == L"mid.mp4" && v[2].name == L"old.mp4");
}

TEST(scan_clips_skips_a_file_being_written) {
  Folder f(L"clips_busy");
  const std::wstring path = f.dir + L"\\a.mp4";
  put(path);
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  CHECK(scan_clips(f.dir, {}).empty());
  CloseHandle(h);
  const auto v = scan_clips(f.dir, {});
  CHECK_EQ(v.size(), size_t(1));
  h = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(scan_clips(f.dir, v) == v);  // unchanged: not opened again
  CloseHandle(h);
  put(path, 0);  // changed just now
  CHECK(scan_clips(f.dir, v).empty());
}

TEST(scan_clips_missing_folder) {
  CHECK(scan_clips(javil_test::tmp_path(L"clips_none"), {}).empty());
  CHECK(scan_clips(L"", {}).empty());
}

TEST(scan_clips_2000_files) {
  Folder f(L"clips_many");
  for (int i = 0; i < 2000; ++i) put(f.dir + L"\\" + std::to_wstring(i) + L".mp4");
  const ULONGLONG t = GetTickCount64();
  const auto v = scan_clips(f.dir, {});
  CHECK(GetTickCount64() - t < 1000);
  CHECK_EQ(v.size(), size_t(2000));
}
