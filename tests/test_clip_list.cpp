#include <windows.h>

#include <string>
#include <vector>

#include "check.h"
#include "core/clip_list.h"
#include "core/session_files.h"
#include "made_files.h"
#include "made_fragments.h"

using namespace javil;
using javil_test::Folder;
using javil_test::put;

namespace {

ClipFile clip(const wchar_t* folder, const wchar_t* name) { return {L"", folder, name}; }

bool lists(const std::vector<ClipFile>& v, const wchar_t* name) {
  for (const ClipFile& c : v)
    if (c.name == name) return true;
  return false;
}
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

TEST(scan_clips_in_a_folder_that_ends_in_a_separator) {  // D:\ does; the shell refuses a path with two in a row
  Folder f(L"clips_root");
  CreateDirectoryW((f.dir + L"\\Game").c_str(), nullptr);
  put(f.dir + L"\\a.mp4");
  put(f.dir + L"\\Game\\b.mp4");
  for (const wchar_t* end : {L"\\", L"/"}) {
    const auto v = scan_clips(f.dir + end, {});
    CHECK_EQ(v.size(), size_t(2));
    for (const ClipFile& c : v) CHECK(c.path == f.dir + end + (c.folder.empty() ? L"" : L"Game\\") + c.name);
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

namespace {

// Clips named by letters, newest first: a capital is a game's, in folder g.
std::vector<ClipFile> named(const char* letters) {
  std::vector<ClipFile> v;
  for (const char* c = letters; *c; ++c) {
    const std::wstring n(1, wchar_t(*c));
    v.push_back({L"x\\" + n + L".mp4", *c < 'a' ? L"g" : L"", n + L".mp4"});
  }
  return v;
}

}  // namespace

TEST(keep_place_stays_on_the_clip) {
  const auto before = named("abcdef");
  ClipPlace p;
  p.sel = 2;
  p.recent_sel = 1;
  p = keep_place(p, before, named("zabcdef"));
  CHECK_EQ(p.sel, 3);
  CHECK_EQ(p.recent_sel, 2);
  CHECK_EQ(p.grid_top, 0);
  CHECK_EQ(p.recent_top, 0);  // at the top, so the new clip shows
  CHECK_EQ(keep_place({0, 0, 0, 0, 0, 2}, before, named("abdef")).sel, 2);   // the next one
  CHECK_EQ(keep_place({0, 0, 0, 0, 0, 2}, before, named("abf")).sel, 2);     // the next one still there
  CHECK_EQ(keep_place({0, 0, 0, 0, 0, 5}, before, named("abcde")).sel, 4);   // the last
  CHECK(keep_place({0, 0, 1, 2, 0, 5}, before, {}) == ClipPlace{});
  CHECK(keep_place({}, {}, before) == ClipPlace{});  // the first list: the newest clip
}

TEST(keep_place_stays_on_the_game) {
  const auto before = named("aBcD");  // ALL CLIPS, g, RECORDINGS
  ClipPlace p;
  p.group = 2;
  p.sel = 1;  // c
  CHECK_EQ(keep_place(p, before, named("ac")).group, 1);
  CHECK_EQ(keep_place(p, before, named("ac")).sel, 1);
  p.group = 1;
  CHECK(keep_place(p, before, named("ac")) == ClipPlace{});  // its last clip went: ALL CLIPS
}

TEST(keep_place_keeps_the_scroll) {
  const char* many = "abcdefghijklmnopqrstuvwxyz";
  const auto before = named(many);
  ClipPlace p;
  p.grid_top = 2;  // i is at the top left
  p.sel = 9;
  p.recent_top = 8;
  p.recent_sel = 9;
  const ClipPlace n = keep_place(p, before, named("1234abcdefghijklmnopqrstuvwxyz"));
  CHECK_EQ(n.grid_top, 3);
  CHECK_EQ(n.recent_top, 12);
  CHECK_EQ(n.sel, 13);
  p.grid_top = 3;  // the last rows: 26 clips are 7 rows
  p.sel = 25;
  CHECK_EQ(keep_place(p, before, named("abcdefghijklmnopq")).grid_top, 1);
}

TEST(clip_selection_moves_and_scrolls) {
  const auto clips = named("abcdefghijklmnopqrstuv");  // 22: rows of 4, the last with 2
  ClipPlace p;
  CHECK(move_selection(p, clips, -1) == p);
  CHECK(move_selection(p, clips, -4) == p);
  p = move_selection(p, clips, 1);
  CHECK_EQ(p.sel, 1);
  for (int i = 0; i < 4; ++i) p = move_selection(p, clips, 4);
  CHECK_EQ(p.sel, 17);
  CHECK_EQ(p.grid_top, 1);
  p = move_selection(p, clips, 4);
  CHECK_EQ(p.sel, 21);
  CHECK_EQ(p.grid_top, 2);
  CHECK(move_selection(p, clips, 4) == p);
  p.sel = 0;  // scrolled out of view by the wheel
  CHECK_EQ(move_selection(p, clips, 1).grid_top, 0);
  ClipPlace r;
  for (int i = 0; i < 5; ++i) r = move_recent(r, clips, 1);
  CHECK_EQ(r.recent_sel, 5);
  CHECK_EQ(r.recent_top, 2);
  CHECK(move_selection({}, {}, 1) == ClipPlace{});
}

TEST(clip_place_is_clamped) {
  ClipPlace p{0, 9, 99, 99, 99, 99};
  const ClipPlace c = clamp_place(p, named("abcdefghijklmnopqrstuv"));
  CHECK_EQ(c.group_top, 0);
  CHECK_EQ(c.recent_top, 18);
  CHECK_EQ(c.grid_top, 2);
  CHECK_EQ(c.sel, 21);
  CHECK(clamp_place({0, 0, -3, -3, -3, -3}, named("ab")) == ClipPlace{});
}

TEST(track_ticks_by_name) {
  using V = std::vector<TrackTick>;
  CHECK(track_ticks({L"Mix", L"Mic", L"Game", L"Discord", L"Browser", L"Other"}) ==
        (V{{L"GAME", 2}, {L"MICROPHONE", 1}, {L"DISCORD", 3}, {L"BROWSER", 4}, {L"OTHER", 5}}));
  CHECK(track_ticks({L"Mix", L"System", L"spotify.exe", L"Recorded window"}) ==
        (V{{L"RECORDED WINDOW", 3}, {L"SPOTIFY", 2}, {L"SYSTEM", 1}}));
  CHECK(track_ticks({L"Mix", L"Mic", L"averyveryverylongname.exe"})[1].label.size() <= 16);
  CHECK(track_ticks({L"Track 1", L"Track 2", L"Track 3"}) == (V{{L"TRACK 2", 1}, {L"TRACK 3", 2}}));
}

TEST(track_ticks_without_parts) {
  using V = std::vector<TrackTick>;
  CHECK(track_ticks({}).empty());
  CHECK(track_ticks({L"Track 1"}) == (V{{L"ONE SOUND TRACK", 0}}));
  CHECK(track_ticks({L"Mix", L"Mic"}) == (V{{L"ONE SOUND TRACK", 0}}));  // one part cannot make up its mix
  CHECK_EQ(track_ticks(std::vector<std::wstring>(14, L"Track 1")).size(), size_t(9));
}

namespace {
// `named` clips and then sessions, newest first, all of game g.
std::vector<ClipFile> with_sessions(const char* clips, const char* sessions) {
  std::vector<ClipFile> v = named(clips);
  for (const char* c = sessions; *c; ++c) {
    const std::wstring n(1, wchar_t(*c));
    v.push_back({L"s\\" + n + L".mp4", L"g", n + L".mp4", 1, 1, true});
  }
  return v;
}
}  // namespace

TEST(sessions_are_a_group_of_their_own) {
  const auto c = with_sessions("Abc", "xy");
  CHECK_EQ(clip_count(c), size_t(3));
  const auto g = clip_groups(c);
  CHECK_EQ(g.size(), size_t(4));
  CHECK(g[0] == (ClipGroup{ClipKind::All, L"", 3}) && g[1] == (ClipGroup{ClipKind::Game, L"g", 1}));
  CHECK(g.back() == (ClipGroup{ClipKind::Session, L"", 2}));
  CHECK(clip_group_label(g.back()) == L"SESSIONS");
  CHECK(clips_of(c, g[0]) == (std::vector<size_t>{0, 1, 2}));
  CHECK(clips_of(c, g[1]) == (std::vector<size_t>{0}));
  CHECK(clips_of(c, g.back()) == (std::vector<size_t>{3, 4}));
  CHECK(clip_kind(c[3]) == ClipKind::Session && clip_label(c[3]) == L"G");
  CHECK(clip_groups(named("Abc")).back().kind == ClipKind::Recording);
  const auto only = with_sessions("", "x");
  CHECK_EQ(clip_count(only), size_t(0));
  CHECK_EQ(clip_groups(only).size(), size_t(2));
}

TEST(sessions_are_not_recent_clips) {
  const auto c = with_sessions("abcdef", "xyz");
  CHECK_EQ(move_recent({}, c, 20).recent_sel, 5);
  CHECK_EQ(clamp_place({0, 0, 9, 9, 0, 0}, c).recent_top, 2);
  CHECK_EQ(clamp_place({0, 0, 0, 0, 0, 20}, c).sel, 5);
  CHECK_EQ(keep_place({0, 0, 0, 5, 0, 0}, c, with_sessions("abcde", "xyz")).recent_sel, 4);
}

TEST(keep_place_when_the_oldest_session_goes) {
  const auto before = with_sessions("ab", "xyz");
  const int group = int(clip_groups(before).size()) - 1;
  const ClipPlace p = keep_place({group, 0, 0, 0, 0, 1}, before, with_sessions("ab", "xy"));
  CHECK(p.group == group && p.sel == 1);
  CHECK_EQ(keep_place({group, 0, 0, 0, 0, 2}, before, with_sessions("ab", "xy")).sel, 1);
  CHECK_EQ(keep_place({group, 0, 0, 0, 0, 1}, before, with_sessions("ab", "wxyz")).sel, 2);
  CHECK_EQ(keep_place({group, 0, 0, 0, 0, 1}, before, with_sessions("ab", "")).group, 0);
}

TEST(scan_sessions_newest_first) {
  Folder f(L"scan_sessions");
  const std::wstring root = sessions_root(f.dir);
  CHECK(scan_sessions(root).empty());
  CreateDirectoryW(root.c_str(), nullptr);
  const auto add = [&](const wchar_t* game, const wchar_t* name, bool box) {
    CreateDirectoryW((root + L"\\" + game).c_str(), nullptr);
    javil_test::put_session(root + L"\\" + game + L"\\" + name, box);
  };
  add(L"One", L"javil_2027-01-01_10-00-00 session.mp4", true);
  add(L"Two", L"javil_2027-01-02_10-00-00 session.mp4", true);
  add(L"One", L"javil_2027-01-01_12-00-00 session.mp4", true);
  add(L"One", L"javil_2027-01-03_12-00-00 session.mp4", false);        // no session's mark
  add(L"One", L"javil_2027-01-04_12-00-00 session.mp4.part", true);  // still recorded
  const auto v = scan_sessions(root);
  CHECK_EQ(v.size(), size_t(3));
  CHECK(v[0].folder == L"Two" && v[1].name == L"javil_2027-01-01_12-00-00 session.mp4" && v[2].name == L"javil_2027-01-01_10-00-00 session.mp4");
  CHECK(v[0].session && v[0].bytes > 0);
  // Its time is when it began, whenever the file was last written.
  const FILETIME t{DWORD(v[0].written), DWORD(v[0].written >> 32)};
  SYSTEMTIME utc{}, local{};
  FileTimeToSystemTime(&t, &utc);
  SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
  CHECK(local.wDay == 2 && local.wHour == 10 && local.wMinute == 0);
  CHECK(scan_clips(f.dir, {}).empty());  // none of them is a clip
}
