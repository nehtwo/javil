#include <windows.h>

#include <string>

#include "check.h"
#include "core/format.h"
#include "core/ipc.h"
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
TEST(replay_save_limit_scales_with_length_and_size) {
  CHECK_EQ(replay_save_limit_ms(10, 0), uint64_t(90000));          // 6 s/min + 30 s
  CHECK_EQ(replay_save_limit_ms(20, 1000000000ull), uint64_t(150000));  // 1 GB: the length floor still wins
  CHECK_EQ(replay_save_limit_ms(0, 0), uint64_t(36000));            // clamped to 1 minute
  CHECK_EQ(replay_save_limit_ms(500, 0), uint64_t(390000));         // clamped to 60
}
TEST(replay_save_limit_throughput_floor_dominates_large_clips) {
  // 3.75 GB (20 min, High): 3 x 3.75 GB at 40 MB/s = 281.25 s, well past the 150 s length floor.
  CHECK_EQ(replay_save_limit_ms(20, 3750000000ull), uint64_t(281250));
  CHECK(replay_save_limit_ms(20, 3750000000ull) > quit_wait_ms(true, 20));
}
TEST(replay_save_limit_is_capped) {
  CHECK_EQ(replay_save_limit_ms(60, 1000000000000ull), uint64_t(900000));
  CHECK_EQ(replay_save_limit_ms(1, ~0ull), uint64_t(900000));
}

TEST(replay_watch_notification_copy) {
  CHECK(replay_saved_title() == L"REPLAY SAVED");
  CHECK(no_replay_title() == L"NO REPLAY RUNNING");
  CHECK(no_replay_body(true) == L"No game is being recorded right now.");
  CHECK(!no_replay_body(false).empty());
  CHECK(no_replay_body(true) != no_replay_body(false));
  CHECK(no_replay_body(true, true) == L"Nothing is buffered yet.");
  CHECK(no_replay_body(true, false, true) == L"Instant replay is starting.");
  CHECK(no_replay_body(false, false, true) == no_replay_body(false));
  CHECK(no_replay_body(true, false, true, true) == L"Instant replay stopped. Change a setting or restart javil to try again.");
  CHECK(no_replay_body(true, false, false, true) == no_replay_body(true));
  CHECK(no_replay_body(true, false, true, false, true) == L"Instant replay is paused while recording.");
  CHECK(no_replay_body(true, false, true, true, true) == L"Instant replay is paused while recording.");
  CHECK(no_replay_body(true, false, true, true, false, true) ==
        L"Instant replay needs a GPU video encoder, and none is available.");
  CHECK(no_replay_body(true, false, true, true, false, false) != no_replay_body(true, false, true, true, false, true));
  CHECK(no_replay_body(true, false, false, false, true) == no_replay_body(true));  // GAMES copy never changes
  CHECK(no_replay_body(true, true, true, false, true) == L"Nothing is buffered yet.");
  CHECK(replay_failed_title(RecorderFailed | DiskFull) == L"NOT ENOUGH DISK SPACE");
  CHECK(replay_failed_title(RecorderFailed | WriteFailed) == L"REPLAY NOT SAVED");
  CHECK(replay_failed_title(RecorderFailed | SaveFailed) == L"REPLAY NOT SAVED");
  CHECK(!replay_failed_body(RecorderFailed | DiskFull).empty());
  CHECK(replay_failed_body(RecorderFailed | SaveFailed) != replay_failed_body(RecorderFailed | WriteFailed));
  CHECK(!replay_failed_body(0).empty());
}

TEST(replay_watch_tracked_game_dropped_from_the_lists) {
  const std::wstring exe = L"D:\\Lib\\common\\Game\\game.exe";
  CHECK(!tracked_game_dropped({}, {}, exe, true));                          // a library game, nothing changed
  CHECK(tracked_game_dropped({}, {L"d:/lib/common/game/GAME.exe"}, exe, true));  // now excluded
  CHECK(tracked_game_dropped({}, {}, exe, false));                          // was only added, no longer is
  CHECK(!tracked_game_dropped({L"D:\\LIB\\common\\game\\game.exe"}, {}, exe, false));  // still added
  CHECK(!tracked_game_dropped({exe}, {exe}, exe, true));                    // added wins over excluded
  CHECK(!tracked_game_dropped({}, {L"D:\\Lib\\common\\Game\\other.exe"}, exe, true));
}

TEST(replay_watch_settings_the_replay_reads) {
  const Settings base = default_settings();
  CHECK(!replay_settings_differ(base, base));
  auto changed = [&](auto edit) {
    Settings s = base;
    edit(s);
    return replay_settings_differ(base, s);
  };
  CHECK(changed([](Settings& s) { s.replay_minutes = 20; }));
  CHECK(changed([](Settings& s) { s.replay_mic = !s.replay_mic; }));
  CHECK(changed([](Settings& s) { s.replay_mode = ReplayMode::Desktop; }));
  CHECK(changed([](Settings& s) { s.replay_mode = ReplayMode::Auto; }));
  CHECK(changed([](Settings& s) { s.fps = 30; }));
  CHECK(changed([](Settings& s) { s.bitrate_mbps = 40; }));
  CHECK(changed([](Settings& s) { s.resolution = ResolutionCap::P720; }));
  CHECK(changed([](Settings& s) { s.mic_device = L"device"; }));
  CHECK(changed([](Settings& s) { s.save_dir = L"X:\\clips"; }));
  CHECK(changed([](Settings& s) { s.separate_tracks = !s.separate_tracks; }));
  CHECK(!changed([](Settings& s) { s.noise_suppression = true; }));  // no microphone in the replay: nothing to filter
  Settings with_mic = base, filtered = base;
  with_mic.replay_mic = filtered.replay_mic = true;
  filtered.noise_suppression = true;
  CHECK(replay_settings_differ(with_mic, filtered));
  CHECK(!changed([](Settings& s) { s.sound_replay_saved = 20; }));  // read when it plays: no restart
  CHECK(!changed([](Settings& s) { s.sound_record_stop = 20; }));  // read by recordings only
  CHECK(changed([](Settings& s) { s.sessions = true; }));
  CHECK(!changed([](Settings& s) { s.sessions_gb = 200; }));  // read again at every check
  // Read by recordings only, or by the tray: no restart.
  CHECK(!changed([](Settings& s) { s.replay = !s.replay; }));
  CHECK(!changed([](Settings& s) { s.mic = !s.mic; }));
  CHECK(!changed([](Settings& s) { s.encoder = VideoEncoder::Cpu; }));
  CHECK(!changed([](Settings& s) { s.camera = !s.camera; }));
  CHECK(!changed([](Settings& s) { s.theme = ThemeId(1); }));
  CHECK(!changed([](Settings& s) { s.replay_games = {L"C:\\a.exe"}; }));
  CHECK(!changed([](Settings& s) { s.replay_excluded = {L"C:\\a.exe"}; }));
}

TEST(replay_watch_part_names) {
  CHECK(is_replay_part_name(L"javil_2026-12-14_18-05-09 replay.mp4.part"));
  CHECK(is_replay_part_name(L"javil_2026-12-14_18-05-09 replay_2.mp4.part"));
  CHECK(is_replay_part_name(L"javil_2026-12-14_18-05-09 replay_12.mp4.part"));
  CHECK(is_replay_part_name(L"JAVIL_2026-12-14_18-05-09 REPLAY.MP4.PART"));
  CHECK(!is_replay_part_name(L"javil_2026-12-14_18-05-09.mp4.part"));         // a recording's
  CHECK(!is_replay_part_name(L"javil_2026-12-14_18-05-09 replay.mp4"));       // the finished clip
  CHECK(!is_replay_part_name(L"javil_2026-12-14_18-05-09 replay_.mp4.part"));
  CHECK(!is_replay_part_name(L"javil_2026-12-14_18-05-09 replay_2x.mp4.part"));
  CHECK(!is_replay_part_name(L"javil_2026-12-1X_18-05-09 replay.mp4.part"));
  CHECK(!is_replay_part_name(L"other_2026-12-14_18-05-09 replay.mp4.part"));
  CHECK(!is_replay_part_name(L"javil_2026-12-14_18-05-09 replays.mp4.part"));
  CHECK(!is_replay_part_name(L"x javil_2026-12-14_18-05-09 replay.mp4.part"));
  CHECK(!is_replay_part_name(L""));
}

TEST(replay_watch_delete_parts_leaves_other_files) {
  const std::wstring dir = javil_test::tmp_path(L"parts");
  CHECK(CreateDirectoryW(dir.c_str(), nullptr));
  const auto touch = [&](const wchar_t* name) {
    const HANDLE h = CreateFileW((dir + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  };
  const auto exists = [&](const wchar_t* name) {
    return GetFileAttributesW((dir + L"\\" + name).c_str()) != INVALID_FILE_ATTRIBUTES;
  };
  const wchar_t* gone[] = {L"javil_2026-12-14_18-05-09 replay.mp4.part", L"javil_2026-12-14_18-05-09 replay_3.mp4.part"};
  const wchar_t* kept[] = {L"javil_2026-12-14_18-05-09.mp4.part", L"javil_2026-12-14_18-05-09 replay.mp4",
                           L"notes.part", L"clip.mp4", L"a clip edit.mp4.part", L"a clip.mp4.javil-part"};
  for (auto n : gone) touch(n);
  for (auto n : kept) touch(n);
  delete_replay_parts(dir);
  for (auto n : gone) CHECK(!exists(n));
  // An edited clip's leftover, but not while one is being saved.
  const wchar_t kEdit[] = L"a clip edit 2.mp4.javil-part";
  touch(kEdit);
  const HANDLE saving = CreateMutexW(nullptr, FALSE, kExportMutexName);
  delete_replay_parts(dir);
  CHECK(exists(kEdit));
  CloseHandle(saving);
  delete_replay_parts(dir);
  CHECK(!exists(kEdit));
  for (auto n : kept) CHECK(exists(n));
  for (auto n : kept) DeleteFileW((dir + L"\\" + n).c_str());
  RemoveDirectoryW(dir.c_str());
}

TEST(replay_watch_delete_parts_one_folder_down) {
  const std::wstring dir = javil_test::tmp_path(L"parts-games"), away = javil_test::tmp_path(L"parts-away");
  const std::wstring part = L"\\javil_2026-12-14_18-05-09 replay.mp4.part";
  const std::wstring game = dir + L"\\Game", deeper = game + L"\\Deeper", link = dir + L"\\Link";
  for (const std::wstring& d : {dir, away, game, deeper}) CHECK(CreateDirectoryW(d.c_str(), nullptr));
  CHECK_EQ(_wsystem((L"mklink /J \"" + link + L"\" \"" + away + L"\" >nul").c_str()), 0);
  const std::wstring files[] = {game + part, deeper + part, away + part, game + L"\\other.part"};
  for (const std::wstring& f : files) {
    const HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  const auto exists = [](const std::wstring& f) { return GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES; };
  CHECK(exists(link + part));  // the link works
  delete_replay_parts(dir);
  CHECK(!exists(game + part));
  CHECK(exists(deeper + part));             // two folders down: not a clip folder
  CHECK(exists(away + part));               // never through a link
  CHECK(exists(game + L"\\other.part"));    // not a replay's
  RemoveDirectoryW(link.c_str());           // the link only
  for (const std::wstring& f : files) DeleteFileW(f.c_str());
  for (const std::wstring& d : {deeper, game, away, dir}) RemoveDirectoryW(d.c_str());
}

TEST(replay_watch_camera_settings_matter_only_with_the_replay_camera_on) {
  Settings off = default_settings();
  Settings on = off;
  on.replay_camera = true;
  CHECK(replay_settings_differ(off, on));  // switching it on or off restarts the replay
  CHECK(replay_settings_differ(on, off));
  auto camera_changes = [](const Settings& base, auto edit) {
    Settings s = base;
    edit(s);
    return replay_settings_differ(base, s);
  };
  CHECK(camera_changes(on, [](Settings& s) { s.camera_device = L"cam"; }));
  CHECK(camera_changes(on, [](Settings& s) { s.camera_w = 640; }));
  CHECK(camera_changes(on, [](Settings& s) { s.camera_h = 480; }));
  CHECK(camera_changes(on, [](Settings& s) { s.camera_aspect = CameraAspect::Square; }));
  CHECK(camera_changes(on, [](Settings& s) { s.camera_size = CameraSize::Large; }));
  CHECK(camera_changes(on, [](Settings& s) { s.camera_corner = CameraCorner::TopLeft; }));
  CHECK(!camera_changes(on, [](Settings& s) { s.camera_on_screen = !s.camera_on_screen; }));  // never shown in replays
  CHECK(!camera_changes(off, [](Settings& s) { s.camera_device = L"cam"; }));  // unused while off
  CHECK(!camera_changes(off, [](Settings& s) { s.camera_corner = CameraCorner::TopLeft; }));
}

TEST(replay_watch_reload_sends_the_mode_even_when_the_spawn_settings_match) {
  Settings games = default_settings();
  games.replay = true;
  Settings desktop = games;
  desktop.replay_mode = ReplayMode::Desktop;
  // A game child ran (spawn = GAMES), a recording took over; save DESKTOP, then GAMES again.
  CHECK(replay_reload(games, desktop, games) == ReplayReload::SettingsReloaded);
  CHECK(replay_reload(desktop, games, games) == ReplayReload::SettingsReloaded);  // the mode changed back: still sent
  // The reverse: a desktop child ran, then GAMES and DESKTOP are saved in turn.
  CHECK(replay_reload(desktop, games, desktop) == ReplayReload::SettingsReloaded);
  CHECK(replay_reload(games, desktop, desktop) == ReplayReload::SettingsReloaded);
  // Nothing changed: nothing is sent.
  CHECK(replay_reload(games, games, games) == ReplayReload::None);
  CHECK(replay_reload(desktop, desktop, desktop) == ReplayReload::None);
  // The switch itself wins; another setting restarts only when it differs from the spawn.
  Settings off = games;
  off.replay = false;
  CHECK(replay_reload(off, games, games) == ReplayReload::SettingChanged);
  Settings longer = games;
  longer.replay_minutes += 1;
  CHECK(replay_reload(games, longer, games) == ReplayReload::SettingsReloaded);
}

TEST(replay_watch_mode_change_differs) {
  Settings g = default_settings(), d = g, a = g;
  d.replay_mode = ReplayMode::Desktop;
  a.replay_mode = ReplayMode::Auto;
  CHECK(replay_settings_differ(g, a));
  CHECK(replay_settings_differ(d, a));
  CHECK(replay_reload(d, a, d) == ReplayReload::SettingsReloaded);
}

TEST(no_replay_body_auto_uses_desktop_texts) {
  const bool screen = replay_films_screen(ReplayMode::Auto);
  CHECK(screen);
  CHECK(no_replay_body(true, false, screen) == L"Instant replay is starting.");
  CHECK(no_replay_body(true, false, screen, true) == no_replay_body(true, false, true, true));
  CHECK(no_replay_body(true, false, screen, false, true) == L"Instant replay is paused while recording.");
}

TEST(session_stopped_texts) {
  CHECK(session_stopped_title() == L"SESSION STOPPED");
  CHECK(session_stopped_body(1) == L"It reached the space for sessions. Instant replay carries on.");
  CHECK(session_stopped_body(2) == L"The drive is nearly full. Instant replay carries on.");
  CHECK(session_stopped_body(3) == L"Its file can't be written. Instant replay carries on.");
}

TEST(replay_watch_roblox_is_the_same_game_after_an_update) {
  const wchar_t* before = L"C:\\Roblox\\Versions\\version-1\\RobloxPlayerBeta.exe";
  const wchar_t* after = L"C:\\Roblox\\Versions\\version-2\\RobloxPlayerBeta.exe";
  SeenGames g;
  CHECK(g.add(before));
  CHECK(!g.add(after));
  CHECK(tracked_game_dropped({}, {before}, after, true));
  CHECK(!tracked_game_dropped({before}, {}, after, false));
}
