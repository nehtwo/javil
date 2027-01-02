#include <windows.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "check.h"
#include "core/own_box.h"
#include "core/replay_logic.h"
#include "core/session_files.h"
#include "made_files.h"
#include "made_fragments.h"

using namespace javil;
using namespace javil_test;

static bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
static const std::wstring kName = L"javil_2027-01-02_18-02-11 session.mp4";

TEST(session_names) {
  SYSTEMTIME t{};
  t.wYear = 2027, t.wMonth = 1, t.wDay = 2, t.wHour = 18, t.wMinute = 2, t.wSecond = 11;
  CHECK_EQ(session_name(t), kName);
  CHECK_EQ(sessions_root(L"D:\\Clips"), std::wstring(L"D:\\Clips\\Javil Sessions"));
  CHECK_EQ(sessions_root(L"D:\\"), std::wstring(L"D:\\Javil Sessions"));
  const auto back = session_start(kName);
  CHECK(back && session_name(*back) == kName);
  CHECK(session_start(L"javil_2027-01-02_18-02-11 session_2.mp4").has_value());
  CHECK(session_start(L"javil_2024-02-29_23-59-59 session_14.mp4").has_value());
  CHECK(is_session_part(kName + L".part"));
  CHECK(is_session_part(L"javil_2027-01-02_18-02-11 session_3.mp4.part"));
  CHECK(!is_session_part(kName));
  CHECK(!session_start(kName + L".part"));
  for (const wchar_t* n :
       {L"", L"javil_2027-01-02_18-02-11.mp4", L"javil_2027-01-02_18-02-11 replay.mp4",
        L"javil_2027-01-02_18-02-11 session edit.mp4", L"javil_2027-01-02_18-02-11 session (1).mp4",
        L"my javil_2027-01-02_18-02-11 session.mp4", L"javil_2027-13-02_18-02-11 session.mp4",
        L"javil_2027-02-29_18-02-11 session.mp4", L"javil_2027-01-02_24-02-11 session.mp4",
        L"javil_2027-01-02_18-02-11 session_.mp4", L"javil_2027-01-02_18-02-11 session_1.mp4",
        L"javil_2027-01-02_18-02-11 session_02.mp4", L"javil_2027-01-02_18-02-11 session_2x.mp4",
        L"javil_2027-01-02_18-02-11 session.mp4 ", L"javil_2027-01-02_18-02-11 session.mov",
        L"javil_2027-1-02_18-02-11 session.mp4", L"javil_2027-01-02_18-02-11 session"}) {
    CHECK(!session_start(n));
    CHECK(!is_session_part(std::wstring(n) + L".part"));
  }
}
TEST(session_notes_round_trip) {
  const std::vector<std::wstring> tracks{L"All sound", L"One, \"two\" and caf\u00e9", L"tab\there\\n\nline", L""};
  const SessionNotes::Part a{1234, {{1, 0}, {2, 48'300}}}, b{5'000'000'000, {{1, 1'230'000}, {2, 1'968'700}}};
  std::string text = tracks_note({L"Old"}) + part_note(a) + mark_note(5000) + tracks_note(tracks) + mark_note(61'000) +
                     part_note(b) + mark_note(7'200'000);
  SessionNotes n = parse_notes(text);
  CHECK(n.tracks == tracks);
  CHECK(n.marks == (std::vector<int64_t>{5000, 61'000, 7'200'000}));
  CHECK(n.parts == (std::vector<SessionNotes::Part>{a, b}));
  CHECK(!n.flags_wrong);
  text += flags_note();
  CHECK(parse_notes(text).flags_wrong);
  text += mark_note(7'300'000);
  text.pop_back();  // torn
  n = parse_notes(text + "");
  CHECK_EQ(n.marks.size(), size_t(3));
  const SessionNotes odd = parse_notes("mark\nmark\tx\nmark\t-5\nmark\t5x\npart\t9\npart\t9\t1\nwhat\t1\n\n\xff\xfe\n");
  CHECK(odd.marks.empty() && odd.parts.empty() && odd.tracks.empty() && !odd.flags_wrong);
}
TEST(delete_session_look_alikes) {
  Folder f(L"sessions"), away(L"away");
  const std::wstring root = sessions_root(f.dir), game = root + L"\\Game", other = f.dir + L"\\Game";
  for (const std::wstring& d : {root, game, game + L"\\Deeper", other, away.dir + L"\\Game"}) CreateDirectoryW(d.c_str(), nullptr);
  const std::wstring real = game + L"\\" + kName;
  put_session(real);
  std::vector<std::wstring> kept{game + L"\\best night.mp4", other + L"\\" + kName, root + L"\\" + kName,
                                 game + L"\\Deeper\\" + kName, away.dir + L"\\Game\\" + kName,
                                 game + L"\\javil_2027-01-02_18-02-11.mp4", game + L"\\javil_2027-01-02_18-02-11 replay.mp4",
                                 game + L"\\" + kName + L".part"};
  for (const std::wstring& p : kept) put_session(p);
  const std::wstring boxless = game + L"\\javil_2027-01-02_18-02-12 session.mp4";
  put_session(boxless, false);
  kept.push_back(boxless);
  const std::wstring folder = game + L"\\javil_2027-01-02_18-02-13 session.mp4";
  CreateDirectoryW(folder.c_str(), nullptr);
  kept.push_back(folder);
  const std::wstring linked_game = root + L"\\Linked";
  CHECK_EQ(_wsystem((L"mklink /J \"" + linked_game + L"\" \"" + away.dir + L"\\Game\" >nul").c_str()), 0);
  kept.push_back(linked_game + L"\\" + kName);
  const std::wstring link = game + L"\\javil_2027-01-02_18-02-14 session.mp4";
  if (CreateSymbolicLinkW(link.c_str(), real.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) kept.push_back(link);

  const auto found = find_sessions(root);
  CHECK_EQ(found.size(), size_t(1));
  if (!found.empty()) {
    CHECK_EQ(found[0].path, real);
    CHECK_EQ(found[0].game, std::wstring(L"Game"));
    CHECK_EQ(found[0].bytes, uint64_t(24 + 108 + session_box(0, 0).size()));
    CHECK_EQ(found[0].start.wSecond, WORD(11));
  }
  for (const std::wstring& p : kept) {
    CHECK(!delete_session(p, root));
    CHECK(there(p));
  }
  CHECK(!delete_session(game + L"\\..\\Game\\Deeper\\" + kName, root));
  CHECK(!delete_session(real, away.dir));
  CHECK(!delete_session(real, L""));
  CHECK(there(real));
  const HANDLE reading = CreateFileW(real.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(!delete_session(real, root));  // a player has it
  CloseHandle(reading);
  CHECK(delete_session(real, root));
  CHECK(!there(real));
  CHECK(!delete_session(real, root));
  CHECK(find_sessions(root).empty());
  CHECK(find_sessions(root + L"\\nothing").empty());
  CHECK(has_session_part(root));
  DeleteFileW((game + L"\\" + kName + L".part").c_str());
  CHECK(!has_session_part(root) && !has_session_part(root + L"\\nothing"));
}
TEST(session_space) {
  constexpr uint64_t GB = 1'000'000'000;
  const auto file = [](const wchar_t* name, uint64_t gb) {
    return SessionFile{std::wstring(L"R\\") + name, L"Game", gb * GB, *session_start(name)};
  };
  const std::vector<SessionFile> v{file(L"javil_2027-01-03_10-00-00 session.mp4", 20),
                                   file(L"javil_2027-01-01_10-00-00 session.mp4", 20),
                                   file(L"javil_2027-01-02_10-00-00 session.mp4", 20)};
  const auto none = [](const std::wstring&) { return false; };
  const auto all = [](const std::wstring&) { return true; };
  const auto oldest = [&](const std::wstring& p) { return p == v[1].path; };
  using S = SpaceStep;
  CHECK(space_step(v, 5 * GB, 50 * GB, none) == (S{S::Delete, 1}));
  CHECK(space_step(v, 5 * GB, 50 * GB, oldest) == (S{S::Delete, 2}));
  CHECK_EQ(int(space_step(v, 5 * GB, 50 * GB, all).what), int(S::End));
  CHECK_EQ(int(space_step({}, 50 * GB, 50 * GB, none).what), int(S::End));
  CHECK_EQ(int(space_step({}, 49 * GB, 50 * GB, none).what), int(S::Fine));
  CHECK_EQ(int(space_step(v, 50 * GB, 50 * GB, none).what), int(S::End));  // deleting could not help
  CHECK_EQ(int(space_step(v, 5 * GB, 65 * GB, none).what), int(S::Fine));
  CHECK_EQ(int(space_step(v, 5 * GB + 1, 65 * GB, none).what), int(S::Delete));
  std::vector<SessionFile> left = v;  // a limit far below what is there: the oldest first until it fits
  std::vector<WORD> days;
  for (int i = 0; i < 10; ++i) {
    const S s = space_step(left, 1 * GB, 30 * GB, none);
    if (s.what != S::Delete) break;
    days.push_back(left[s.which].start.wDay);
    left.erase(left.begin() + ptrdiff_t(s.which));
  }
  CHECK(days == (std::vector<WORD>{1, 2}));
  CHECK_EQ(left.size(), size_t(1));
  CHECK_EQ(session_drive_floor(0), 5 * GB);
  CHECK_EQ(session_drive_floor(2 * GB), 5 * GB);
  CHECK_EQ(session_drive_floor(10 * GB), 21 * GB);
  CHECK_EQ(clamp_sessions_gb(7), 10);
  CHECK_EQ(clamp_sessions_gb(-1), 10);
  CHECK_EQ(clamp_sessions_gb(504), 500);
  CHECK_EQ(clamp_sessions_gb(2147483647), 500);
  CHECK_EQ(clamp_sessions_gb(55), 60);
  CHECK_EQ(clamp_sessions_gb(54), 50);
}
TEST(session_holds) {
  const std::wstring a = L"X:\\Javil Sessions\\Caf\u00c9\\one.mp4", lower = L"x:\\javil sessions\\caf\u00e9\\ONE.mp4";
  CHECK(!session_held(a));
  auto one = std::make_unique<SessionHold>(a), two = std::make_unique<SessionHold>(lower);
  CHECK(session_held(a) && session_held(lower));
  CHECK(!session_held(L"X:\\Javil Sessions\\Caf\u00c9\\two.mp4"));
  one.reset();
  CHECK(session_held(a));
  two.reset();
  CHECK(!session_held(a) && !session_held(lower));
}
TEST(session_space_texts) {
  constexpr uint64_t GB = 1'000'000'000;
  CHECK_EQ(session_hours_text(50 * GB, replay_estimate_bytes(15, 60, 1)), std::wstring(L"ABOUT 7 HOURS"));
  CHECK_EQ(session_hours_text(10 * GB, 10 * GB), std::wstring(L"ABOUT 1 HOUR"));
  CHECK_EQ(session_hours_text(10 * GB, 11 * GB), std::wstring(L"UNDER 1 HOUR"));
  CHECK_EQ(session_used_text(31 * GB + GB / 3), std::wstring(L"31 GB USED"));
  CHECK_EQ(session_used_text(GB - 1), std::wstring(L"UNDER 1 GB USED"));
  CHECK_EQ(session_used_text(0), std::wstring(L"0 GB USED"));
  CHECK_EQ(session_space_text(31 * GB + GB / 3, 50), std::wstring(L"31 OF 50 GB"));
  CHECK_EQ(session_space_text(GB / 2, 500), std::wstring(L"UNDER 1 OF 500 GB"));
}
TEST(session_bytes_count_the_running_one) {
  Folder f(L"sessionbytes");
  const std::wstring root = sessions_root(f.dir), game = root + L"\\Game";
  CHECK_EQ(sessions_bytes(root), uint64_t(0));
  CreateDirectoryW(root.c_str(), nullptr);
  CreateDirectoryW(game.c_str(), nullptr);
  put_session(game + L"\\" + kName);
  const uint64_t one = sessions_bytes(root);
  CHECK(one > 0);
  put_session(game + L"\\javil_2027-01-02_19-00-00 session.mp4.part");
  put_session(game + L"\\holiday.mp4");
  CHECK_EQ(sessions_bytes(root), 2 * one);
}

TEST(session_clip_names) {
  std::vector<std::wstring> taken;
  const auto name = [&](const std::wstring& session, int64_t ms) {
    return session_clip_name(session, ms, [&](const std::wstring& p) { return std::find(taken.begin(), taken.end(), p) != taken.end(); });
  };
  const std::wstring at = L"D:\\Clips\\Javil Sessions\\Game\\", game = L"D:\\Clips\\Game\\";
  const std::wstring late = at + L"javil_2027-01-02_23-59-50 session.mp4";
  CHECK_EQ(name(late, 0), game + L"javil_2027-01-02_23-59-50.mp4");
  CHECK_EQ(name(late, 20'000), game + L"javil_2027-01-03_00-00-10.mp4");
  CHECK_EQ(name(late, 20'999), game + L"javil_2027-01-03_00-00-10.mp4");
  CHECK_EQ(name(at + L"javil_2027-01-02_23-59-50 session_2.mp4", 20'000), game + L"javil_2027-01-03_00-00-10.mp4");
  taken = {game + L"javil_2027-01-03_00-00-10.mp4"};
  CHECK_EQ(name(late, 20'000), game + L"javil_2027-01-03_00-00-10 2.mp4");
  taken.push_back(game + L"javil_2027-01-03_00-00-10 2.mp4");
  CHECK_EQ(name(late, 20'000), game + L"javil_2027-01-03_00-00-10 3.mp4");
  CHECK_EQ(name(L"D:\\Javil Sessions\\Game\\" + kName, 0), std::wstring(L"D:\\Game\\javil_2027-01-02_18-02-11.mp4"));
  for (const std::wstring& p : {game + kName, at + L"holiday.mp4", L"D:\\Clips\\Javil Sessions\\" + kName, kName, game + L"javil_2027-01-02_18-02-11 replay.mp4"})
    CHECK(name(p, 0).empty());
}
