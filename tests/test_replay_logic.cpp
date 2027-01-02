#include "check.h"
#include "core/replay_logic.h"

using namespace javil;

namespace {
bool within5(uint64_t v, double want) { return double(v) >= want * 0.95 && double(v) <= want * 1.05; }
}  // namespace

TEST(replay_minutes_clamp) {
  CHECK_EQ(clamp_replay_minutes(0), 10);
  CHECK_EQ(clamp_replay_minutes(-3), 10);
  CHECK_EQ(clamp_replay_minutes(61), 10);
  CHECK_EQ(clamp_replay_minutes(1), 1);
  CHECK_EQ(clamp_replay_minutes(37), 37);
  CHECK_EQ(clamp_replay_minutes(60), 60);
  CHECK(is_replay_preset(5) && is_replay_preset(10) && is_replay_preset(20));
  CHECK(!is_replay_preset(15) && !is_replay_preset(37));
}

TEST(replay_estimate_from_mbps) {
  CHECK(within5(replay_estimate_bytes(15, 20), 2.28e9));
  CHECK(within5(replay_estimate_bytes(25, 20), 3.78e9));
  CHECK(within5(replay_estimate_bytes(100, 20), 15.02e9));
  CHECK_EQ(replay_estimate_bytes(15, 0), uint64_t(0));
  CHECK_EQ(replay_estimate_bytes(40, 1), (uint64_t(40'000'000) + 192000) * 60 / 8);
  CHECK_EQ(replay_estimate_bytes(40, 1, 6), (uint64_t(40'000'000) + 6 * 192000) * 60 / 8);
}

TEST(replay_estimate_label_formats) {
  CHECK(replay_estimate_label(3750000000ull) == L"ABOUT 3.8 GB ON DISK");
  CHECK(replay_estimate_label(3649000000ull) == L"ABOUT 3.6 GB ON DISK");
  CHECK(replay_estimate_label(1000000000ull) == L"ABOUT 1.0 GB ON DISK");
  CHECK(replay_estimate_label(850000000ull) == L"ABOUT 850 MB ON DISK");
  CHECK(replay_estimate_label(999400000ull) == L"ABOUT 999 MB ON DISK");
  CHECK(replay_estimate_label(999600000ull) == L"ABOUT 1.0 GB ON DISK");  // not "1000 MB"
  CHECK(replay_estimate_label(999499999ull) == L"ABOUT 999 MB ON DISK");
  CHECK(replay_estimate_label(0) == L"ABOUT 0 MB ON DISK");
}

TEST(replay_space_checks) {
  const uint64_t est = 2000000000ull;
  CHECK(replay_start_space_ok(2 * est + 1000000000ull, est));
  CHECK(!replay_start_space_ok(2 * est + 1000000000ull - 1, est));
  const uint64_t cut = 500000000ull, pad = 256ull * 1024 * 1024;
  CHECK(replay_save_space_ok(cut + pad + 200ull * 1024 * 1024 + cut + pad, 0, true, cut));
  CHECK(!replay_save_space_ok(cut + pad, cut + pad, false, cut));  // the buffer drive also needs its pacer floor
}

TEST(replay_save_space_both_drives) {
  const uint64_t cut = 500000000ull, pad = 256ull * 1024 * 1024, floor = 200ull * 1024 * 1024;
  const uint64_t buffer_need = cut + floor + pad, save_need = cut + pad;
  CHECK(replay_save_space_ok(buffer_need, save_need, false, cut));
  CHECK(!replay_save_space_ok(buffer_need - 1, save_need, false, cut));  // the cut would not fit beside the buffer
  CHECK(!replay_save_space_ok(buffer_need, save_need - 1, false, cut));  // the clip would not fit
  CHECK(replay_save_space_ok(buffer_need + save_need, 0, true, cut));    // one drive: both at once
  CHECK(!replay_save_space_ok(buffer_need + save_need - 1, ~0ull, true, cut));
  CHECK(!replay_save_space_ok(2 * cut, 2 * cut, true, cut));
}

TEST(replay_tooltip_desktop_text) { CHECK(replay_tooltip_desktop() == L"INSTANT REPLAY: DESKTOP"); }

TEST(replay_tooltip_cut) {
  CHECK(replay_tooltip_on(L"Game") == L"REPLAY ON \u2014 Game");
  const std::wstring longname(300, L'x');
  const std::wstring t = replay_tooltip_on(longname);
  CHECK_EQ(t.size(), (size_t)127);
  CHECK(t.substr(0, 12) == L"REPLAY ON \u2014 ");
  CHECK(t.substr(t.size() - 3) == L"...");
  const std::wstring exact(127 - 12, L'y');  // fits exactly: untouched
  CHECK(replay_tooltip_on(exact) == L"REPLAY ON \u2014 " + exact);
}

TEST(replay_tooltip_never_splits_a_surrogate_pair) {
  // 12 chars of prefix + 111 x + a pair straddling the cut at 124.
  std::wstring name(111, L'x');
  name += L"\U0001F3AE\U0001F3AE\U0001F3AE";
  const std::wstring t = replay_tooltip_on(name);
  CHECK(t.size() <= 127);
  CHECK(t.substr(t.size() - 3) == L"...");
  const wchar_t last = t[t.size() - 4];
  CHECK(!(last >= 0xD800 && last <= 0xDBFF));
  const std::wstring c = replay_tooltip_cant_capture(std::wstring(300, L'z'));
  CHECK_EQ(c.size(), (size_t)127);
  CHECK(replay_tooltip_cant_capture(L"Game") == L"REPLAY CAN'T CAPTURE Game");
  std::wstring pair(100, L'x');
  pair += L"\U0001F3AE\U0001F3AE\U0001F3AE\U0001F3AE";
  const std::wstring p = replay_tooltip_cant_capture(pair);
  CHECK(p.size() <= 127);
  const wchar_t pl = p[p.size() - 4];
  CHECK(!(pl >= 0xD800 && pl <= 0xDBFF));
}

TEST(replay_sound_games_records_the_window_app) {
  Settings s = default_settings();
  s.app_sound = false;
  s.system_sound = true;
  s.mic = false;
  s.replay_mic = true;
  s.separate_tracks = false;
  s.fps = 45;
  const Settings r = replay_sound_settings(s, false);
  CHECK(r.app_sound);
  CHECK(r.app_exes == std::vector<std::wstring>{kRecordedWindowApp});
  CHECK(!r.system_sound);
  CHECK(r.mic);
  CHECK(!r.separate_tracks);
  CHECK_EQ(r.fps, 45);
}

TEST(replay_sound_desktop_records_system_sound) {
  Settings s = default_settings();
  s.app_sound = true;
  s.app_exes = {L"game.exe"};
  s.system_sound = false;
  s.mic = true;
  s.replay_mic = false;
  s.separate_tracks = false;
  s.fps = 45;
  const Settings r = replay_sound_settings(s, true);
  CHECK(!r.app_sound);
  CHECK(r.app_exes.empty());
  CHECK(r.system_sound);
  CHECK(!r.mic);
  CHECK(!r.separate_tracks);
  CHECK_EQ(r.fps, 45);
  s.replay_mic = true;
  CHECK(replay_sound_settings(s, true).mic);
}

TEST(replay_sound_settings_groups) {
  // SEPARATE TRACKS: the mix is every program's sound in every mode, the groups split it.
  Settings s = default_settings();
  s.separate_tracks = true;
  s.system_sound = false;
  s.app_sound = true;
  s.app_exes = {L"spotify.exe"};
  for (const bool desktop : {false, true})
    for (const bool mic : {false, true}) {
      s.replay_mic = mic;
      s.mic = !mic;
      const Settings r = replay_sound_settings(s, desktop);
      CHECK(r.separate_tracks && r.system_sound && !r.app_sound);
      CHECK(r.app_exes.empty());
      CHECK_EQ(r.mic, mic);
    }
}

TEST(sound_track_count_by_settings) {
  Settings s = default_settings();
  s.separate_tracks = true;
  for (const ReplayMode m : {ReplayMode::Games, ReplayMode::Desktop, ReplayMode::Auto}) {
    s.replay_mode = m;
    s.replay_mic = false;
    CHECK_EQ(sound_track_count(s, true), 5);
    s.replay_mic = true;
    CHECK_EQ(sound_track_count(s, true), 6);
  }
  s.separate_tracks = false;
  CHECK_EQ(sound_track_count(s, true), 1);

  s = default_settings();
  s.separate_tracks = true;
  CHECK_EQ(sound_track_count(s, false), 0);  // no sound chosen
  s.mic = true;
  CHECK_EQ(sound_track_count(s, false), 1);
  s.system_sound = true;
  CHECK_EQ(sound_track_count(s, false), 6);
  s.separate_tracks = false;
  CHECK_EQ(sound_track_count(s, false), 1);
  s.separate_tracks = true;
  s.mic = s.system_sound = false;
  s.app_sound = true;
  s.app_exes = {L"game.exe", L"discord.exe"};
  CHECK_EQ(sound_track_count(s, false), 3);
  s.app_exes = {L"game.exe"};
  CHECK_EQ(sound_track_count(s, false), 1);
}

TEST(replay_arg_parse) {
  const auto d = parse_replay_arg(L"desktop");
  CHECK(d && d->mode == ReplayMode::Desktop && d->pid == 0);
  const auto g = parse_replay_arg(L"4321");
  CHECK(g && g->mode == ReplayMode::Games && g->pid == 4321);
  CHECK(parse_replay_arg(L"4294967295")->pid == 4294967295u);
  CHECK(!parse_replay_arg(L"0"));
  CHECK(!parse_replay_arg(L""));
  CHECK(!parse_replay_arg(L"4294967296"));
  CHECK(!parse_replay_arg(L"12x"));
  CHECK(!parse_replay_arg(L"-5"));
  CHECK(!parse_replay_arg(L"Desktop"));
  CHECK(!parse_replay_arg(L"desktop1"));
}

TEST(parse_replay_arg_auto) {
  const auto a = parse_replay_arg(L"auto");
  CHECK(a && a->mode == ReplayMode::Auto && a->pid == 0);
  const auto d = parse_replay_arg(L"desktop");
  CHECK(d && d->mode == ReplayMode::Desktop);
  const auto g = parse_replay_arg(L"1234");
  CHECK(g && g->mode == ReplayMode::Games && g->pid == 1234);
  CHECK(!parse_replay_arg(L"0"));
  CHECK(!parse_replay_arg(L""));
  CHECK(!parse_replay_arg(L"autox"));
}

TEST(replay_tooltip_whole_session) {
  CHECK(replay_tooltip_on(L"Game", true) == L"REPLAY ON \u2014 Game + whole session");
  const std::wstring t = replay_tooltip_on(std::wstring(300, L'x'), true);
  CHECK(t.size() == 127 && t.ends_with(L"x... + whole session"));
  CHECK(replay_tooltip_auto(true, true) == L"INSTANT REPLAY: AUTO (GAME) + whole session");
  CHECK(replay_tooltip_auto(false, true) == L"INSTANT REPLAY: AUTO (DESKTOP)");
}
TEST(replay_tooltip_auto_texts) {
  CHECK(replay_tooltip_auto(true) == L"INSTANT REPLAY: AUTO (GAME)");
  CHECK(replay_tooltip_auto(false) == L"INSTANT REPLAY: AUTO (DESKTOP)");
}

TEST(auto_step_game_then_desktop) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, true, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, true, 1100) == AutoStep::None);
  CHECK(auto_step(t, 0u, false, false, 2000) == AutoStep::FilmDesktop);
  CHECK(auto_step(t, 0u, false, false, 2100) == AutoStep::None);
}

TEST(auto_step_same_request_twice_is_quiet) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, true, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, 5u, true, true, 1250) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, true, 1500) == AutoStep::None);
}

TEST(auto_step_retries_a_missing_window) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, true, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, 0u, false, false, 2000) == AutoStep::FilmDesktop);
  // Already on the desktop: a pid without a window changes nothing, and retries.
  CHECK(auto_step(t, 5u, true, false, 3000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, false, 8000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, true, 9000) == AutoStep::FilmGame);
}

TEST(auto_step_missing_window_while_filming_a_game_goes_to_desktop) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, true, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, 6u, true, false, 2000) == AutoStep::FilmDesktop);
  CHECK(auto_step(t, std::nullopt, true, false, 5000) == AutoStep::None);
}

TEST(auto_step_gives_up_after_the_retry_window) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, false, 1000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, false, 10000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, false, 11500) == AutoStep::None);  // 10.5 s: given up
  CHECK(auto_step(t, std::nullopt, true, true, 12000) == AutoStep::None);   // found soon after: not looked at yet
  CHECK(auto_step(t, 5u, true, true, 12100) == AutoStep::FilmGame);         // a new request starts over
}

TEST(auto_step_dead_pid_goes_to_desktop) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, true, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, 7u, false, false, 2000) == AutoStep::FilmDesktop);
  CHECK(auto_step(t, std::nullopt, false, false, 2250) == AutoStep::None);
}

TEST(auto_step_slow_recheck_after_giving_up) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 0, 1000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 0, 11500) == AutoStep::None);  // given up
  CHECK(t.given_up);
  CHECK(!auto_wants_look(t, false, 12000));  // a live game's windows are looked at only now and then
  CHECK(auto_wants_look(t, true, 12000));    // a new request is always looked at
  CHECK(auto_wants_look(t, false, 11500 + kAutoRecheckMs));
  CHECK(auto_step(t, std::nullopt, true, 0, 13000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 21, 13500) == AutoStep::None);  // too soon after the last look
  CHECK(auto_step(t, std::nullopt, true, 21, 14500) == AutoStep::FilmGame);  // a long load's window, filmed late
  CHECK(t.window == 21);
  CHECK(auto_wants_look(t, false, 14600));  // while a game is filmed: every pass
}

TEST(auto_step_no_first_frame_leaves_the_window) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 11, 3000, false, false) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 11, 1000 + kAutoFirstFrameMs, false, false) == AutoStep::FilmDesktop);
  CHECK(t.given_up && t.filming == 0);
  // The window that sent nothing is not filmed again for this request, however often it is seen.
  CHECK(auto_step(t, std::nullopt, true, 11, 8000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 11, 12000) == AutoStep::None);
  CHECK(t.given_up);
  // Another window of the same game is.
  CHECK(auto_step(t, std::nullopt, true, 12, 14000) == AutoStep::FilmGame);
  CHECK(t.window == 12);
}

TEST(auto_step_first_frame_keeps_the_window) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 11, 2000, false, true) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 11, 9000, false, false) == AutoStep::None);  // a frame came once: enough
  CHECK(t.framed);
}

TEST(auto_step_refused_window_tried_again_on_a_new_request) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 11, 7000, false, false) == AutoStep::FilmDesktop);
  CHECK(auto_step(t, 0u, false, 0, 8000) == AutoStep::None);
  CHECK(auto_step(t, 5u, true, 11, 9000) == AutoStep::FilmGame);  // back in front: one more try
}

TEST(auto_step_missing_window_has_a_grace) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 0, 2000) == AutoStep::None);   // missing for one pass: stay
  CHECK(auto_step(t, std::nullopt, true, 11, 2500) == AutoStep::None);  // back: the count starts over
  CHECK(auto_step(t, std::nullopt, true, 0, 3000) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 0, 3000 + kAutoMissingMs - 1) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 0, 3000 + kAutoMissingMs) == AutoStep::FilmDesktop);
  CHECK(!t.given_up);
  // A fresh retry window from there.
  CHECK(auto_step(t, std::nullopt, true, 11, 12000) == AutoStep::FilmGame);
}

TEST(auto_step_lost_window_or_exit_skips_the_grace) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 0, 1250, true) == AutoStep::FilmDesktop);  // its window closed
  CHECK(auto_step(t, std::nullopt, true, 12, 1500) == AutoStep::FilmGame);         // its next one
  CHECK(auto_step(t, std::nullopt, false, 0, 1750) == AutoStep::FilmDesktop);      // the game exited
}

TEST(auto_step_follows_a_swapped_window) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 12, 2000) == AutoStep::FilmGame);  // the game showed another window
  CHECK(t.window == 12 && t.filming == 5);
  // Its first frame is due 5 s after the swap, not after the first window.
  CHECK(auto_step(t, std::nullopt, true, 12, 6500, false, false) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 12, 2000 + kAutoFirstFrameMs, false, false) == AutoStep::FilmDesktop);
}

TEST(auto_step_refused_window_never_swapped_back_to) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 11, 6000, false, false) == AutoStep::FilmDesktop);  // 11 sent nothing
  CHECK(auto_step(t, std::nullopt, true, 12, 7500) == AutoStep::FilmGame);
  CHECK(auto_step(t, std::nullopt, true, 12, 8000, false, true) == AutoStep::None);
  // 11 is the largest again: as if no window, so the grace, then the desktop; never 11 again.
  CHECK(auto_step(t, std::nullopt, true, 11, 8500) == AutoStep::None);
  CHECK(auto_step(t, std::nullopt, true, 11, 8500 + kAutoMissingMs) == AutoStep::FilmDesktop);
}

TEST(auto_step_window_that_would_not_film_is_retried) {
  AutoTarget t;
  CHECK(auto_step(t, 5u, true, 11, 1000) == AutoStep::FilmGame);
  auto_film_failed(t);
  CHECK(t.filming == 0 && t.window == 0);
  CHECK(auto_step(t, std::nullopt, true, 11, 1250) == AutoStep::FilmGame);
}

TEST(replay_test_flags_per_mode) {
  const auto ok = [](ReplayTestFlags f) { return replay_test_flags_ok(f); };
  ReplayTestFlags games;
  games.pid = true;
  CHECK(ok(games));
  CHECK(!ok(ReplayTestFlags{}));  // nothing to film
  ReplayTestFlags g = games;
  g.monitor = true;
  CHECK(!ok(g));
  g = games;
  g.exclude_pid = true;
  CHECK(!ok(g));
  g = games;
  g.game_at = true;
  CHECK(!ok(g));
  g = games;
  g.desktop_at = true;
  CHECK(!ok(g));

  ReplayTestFlags desk;
  desk.desktop = true;
  CHECK(ok(desk));
  desk.monitor = desk.exclude_pid = true;
  CHECK(ok(desk));
  ReplayTestFlags d = desk;
  d.pid = true;
  CHECK(!ok(d));
  d = desk;
  d.game_at = true;
  CHECK(!ok(d));
  d = desk;
  d.desktop_at = true;
  CHECK(!ok(d));

  ReplayTestFlags aut;
  aut.autom = true;
  CHECK(ok(aut));  // the desktop phase only
  aut.exclude_pid = true;
  CHECK(ok(aut));
  ReplayTestFlags a = aut;
  a.pid = a.game_at = a.desktop_at = true;
  CHECK(ok(a));
  a = aut;
  a.pid = true;  // --pid without --game-at
  CHECK(!ok(a));
  a = aut;
  a.game_at = true;  // --game-at without --pid
  CHECK(!ok(a));
  a = aut;
  a.desktop_at = true;
  CHECK(ok(a));
  a = aut;
  a.monitor = true;
  CHECK(!ok(a));
  a = aut;
  a.desktop = true;
  CHECK(!ok(a));
}

TEST(replay_seconds_parse) {
  CHECK(parse_replay_seconds(L"0") == 0.0);
  CHECK(parse_replay_seconds(L"12.5") == 12.5);
  CHECK(parse_replay_seconds(L"14400") == 14400.0);
  CHECK(!parse_replay_seconds(L""));
  CHECK(!parse_replay_seconds(L"-1"));
  CHECK(!parse_replay_seconds(L"14401"));
  CHECK(!parse_replay_seconds(L"5s"));
  CHECK(!parse_replay_seconds(L"abc"));
  CHECK(!parse_replay_seconds(L"nan"));
}

TEST(replay_clip_game_by_mode) {
  constexpr uint64_t kMin = 60'000;
  ReplayGame g;
  g.tracked = L"Fortnite";
  g.on_screen = L"Portal";
  CHECK(replay_clip_game(ReplayMode::Games, g, 5 * kMin) == L"Fortnite");
  CHECK(replay_clip_game(ReplayMode::Desktop, g, 5 * kMin) == L"Portal");
  g.on_screen.clear();
  CHECK(replay_clip_game(ReplayMode::Desktop, g, 5 * kMin).empty());  // `tracked` is not for the desktop
}
TEST(replay_clip_game_auto_after_the_game) {
  constexpr uint64_t kMin = 60'000;
  ReplayGame g;
  g.on_screen = L"Portal";
  CHECK(replay_clip_game(ReplayMode::Auto, g, 5 * kMin).empty());  // no game filmed yet
  g.tracked = L"Fortnite";
  g.filming = true;
  CHECK(replay_clip_game(ReplayMode::Auto, g, 5 * kMin) == L"Fortnite");
  g.filming = false;
  g.ended_ms_ago = 4 * kMin;
  CHECK(replay_clip_game(ReplayMode::Auto, g, 5 * kMin) == L"Fortnite");  // the clip still shows it
  CHECK(replay_clip_game(ReplayMode::Auto, g, 3 * kMin).empty());
  CHECK(replay_clip_game(ReplayMode::Auto, g, 4 * kMin).empty());  // ended as the clip begins
}

TEST(replay_wait_slot_maps_both_modes) {
  // With a game: objects 0-3 are slots 0-3, the queue is 4.
  for (uint32_t i = 0; i < 4; ++i) CHECK_EQ(replay_wait_slot(i, true), int(i));
  CHECK_EQ(replay_wait_slot(4, true), kReplayWaitMessage);
  CHECK_EQ(replay_wait_slot(5, true), -1);
  // Desktop: objects 0-2 are slots 1-3, the queue (index 3) is still the message, never "save done".
  for (uint32_t i = 0; i < 3; ++i) CHECK_EQ(replay_wait_slot(i, false), int(i + 1));
  CHECK_EQ(replay_wait_slot(3, false), kReplayWaitMessage);
  CHECK_EQ(replay_wait_slot(4, false), -1);
  CHECK_EQ(replay_wait_slot(258, false), -1);  // WAIT_TIMEOUT
  CHECK_EQ(replay_wait_slot(0xFFFFFFFFu, true), -1);  // WAIT_FAILED
}

TEST(replay_size_is_the_estimate_without_its_words) {
  CHECK(replay_size_text(3800000000ull) == L"3.8 GB");
  CHECK(replay_size_text(850000000ull) == L"850 MB");
  CHECK(replay_size_text(999600000ull) == L"1.0 GB");
}
