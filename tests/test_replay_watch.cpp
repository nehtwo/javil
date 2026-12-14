#include <windows.h>

#include <string>

#include "check.h"
#include "core/format.h"
#include "core/replay_watch.h"

using namespace javil;

TEST(replay_watch_seen_set_ignores_case_and_slashes) {
  SeenGames s(L"C:\\Games\\common\\Game A\\a.exe\r\n\r\nc:/games/common/game a/A.EXE\nD:\\Other\\b.exe");
  CHECK_EQ(s.size(), size_t(2));
  CHECK(!s.add(L"c:\\GAMES\\Common\\Game A\\a.exe"));
  CHECK(!s.add(L"D:/Other/B.exe"));
  CHECK(s.add(L"E:\\New\\c.exe"));
  CHECK(!s.add(L"e:\\new\\C.EXE"));  // listed from the first add on
  CHECK(!s.add(L""));
  CHECK_EQ(s.size(), size_t(3));
}

TEST(replay_watch_seen_text_encodings) {
  CHECK(decode_seen_text("") == L"");
  CHECK(decode_seen_text("C:\\a.exe\r\n") == L"C:\\a.exe\r\n");
  CHECK(decode_seen_text("\xEF\xBB\xBF" "C:\\a.exe") == L"C:\\a.exe");
  CHECK(decode_seen_text("C:\\Spiel\xC3\xBC.exe") == L"C:\\Spiel\u00fc.exe");
  CHECK(decode_seen_text(std::string("\xFF\xFE" "C\0:\0", 6)) == L"C:");
  CHECK_EQ(seen_line(L"C:\\Spiel\u00fc.exe"), std::string("C:\\Spiel\xC3\xBC.exe\r\n"));
}

TEST(replay_watch_seen_file_round_trip) {
  const std::wstring dir = javil_test::tmp_path(L"seen");
  const std::wstring file = dir + L"\\replay_seen.txt";  // the folder does not exist yet
  CHECK_EQ(load_seen(file).size(), size_t(0));
  CHECK(append_seen(file, L"C:\\Games\\common\\Game A\\a.exe"));
  CHECK(append_seen(file, L"D:\\Spiel\u00fc\\b.exe"));
  SeenGames s = load_seen(file);
  CHECK_EQ(s.size(), size_t(2));
  CHECK(!s.add(L"d:\\spiel\u00fc\\B.exe"));
  CHECK(s.add(L"E:\\c.exe"));
  CHECK(!append_seen(L"", L"E:\\c.exe"));
  DeleteFileW(file.c_str());
  RemoveDirectoryW(dir.c_str());
}

TEST(replay_watch_poll_edges) {
  FrontEdge e;
  CHECK(e.step(0, 0) == PollStep::None);        // nothing, never a game
  CHECK(e.step(0, 42) == PollStep::Front);      // a new game (the tray opened its handle first)
  CHECK(e.step(42, 42) == PollStep::Front);     // every poll while it stays in front
  CHECK(e.step(42, 0) == PollStep::LeftFront);  // once, on the edge
  CHECK(e.step(42, 0) == PollStep::None);
  CHECK(e.step(42, 42) == PollStep::Front);     // back in front
  CHECK(e.step(42, 7) == PollStep::LeftFront);  // another game in front while 42 is tracked
  CHECK(e.step(42, 7) == PollStep::None);
  CHECK(e.step(0, 7) == PollStep::Front);       // 42 exited: 7 can be tracked
}

TEST(replay_watch_rules_throttle) {
  CHECK(!rules_rebuild_due(1000, 1000));
  CHECK(!rules_rebuild_due(1000 + kRulesRebuildMs - 1, 1000));
  CHECK(rules_rebuild_due(1000 + kRulesRebuildMs, 1000));
  CHECK(rules_rebuild_due(500, 1000));  // a clock going back never blocks a rebuild
}

TEST(replay_watch_quit_wait) {
  CHECK_EQ(quit_wait_ms(false, 20), uint64_t(10000));
  CHECK_EQ(quit_wait_ms(true, 10), uint64_t(25000));
  CHECK_EQ(quit_wait_ms(true, 60), uint64_t(100000));
  CHECK_EQ(quit_wait_ms(true, 0), uint64_t(11500));    // clamped to 1 minute
  CHECK_EQ(quit_wait_ms(true, 500), uint64_t(100000));  // clamped to 60
}

TEST(replay_watch_notification_copy) {
  CHECK(replay_saved_title() == L"REPLAY SAVED");
  CHECK(no_replay_title() == L"NO REPLAY RUNNING");
  CHECK(no_replay_body(true) == L"No game is being recorded right now.");
  CHECK(!no_replay_body(false).empty());
  CHECK(no_replay_body(true) != no_replay_body(false));
  CHECK(replay_failed_title(RecorderFailed | DiskFull) == L"NOT ENOUGH DISK SPACE");
  CHECK(replay_failed_title(RecorderFailed | WriteFailed) == L"REPLAY NOT SAVED");
  CHECK(replay_failed_title(RecorderFailed | SaveFailed) == L"REPLAY NOT SAVED");
  CHECK(!replay_failed_body(RecorderFailed | DiskFull).empty());
  CHECK(replay_failed_body(RecorderFailed | SaveFailed) != replay_failed_body(RecorderFailed | WriteFailed));
  CHECK(!replay_failed_body(0).empty());
}
