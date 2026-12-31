#include "check.h"
#include "core/ipc.h"
#include "core/panel_layout.h"
#include "core/settings.h"
#include "core/replay_logic.h"
#include "core/settings_model.h"

using namespace javil;

namespace {

std::array<Hotkey, kHotkeyActionCount> default_keys() { return default_settings().hotkeys; }

// Answers like a tray that replied `reply`, and counts how often it was asked.
struct FakeTray {
  std::optional<LRESULT> reply;
  int asked = 0;
  std::function<std::optional<LRESULT>()> fn() {
    return [this]() {
      ++asked;
      return reply;
    };
  }
};

}  // namespace

TEST(rebind_conflict_never_asks_the_tray) {
  FakeTray tray{kTryHotkeyOk};
  const Hotkey stop_key{MOD_ALT | MOD_SHIFT, 'S'};
  RebindVerdict v = decide_rebind(default_keys(), HotkeyAction::Region, stop_key, tray.fn());
  CHECK(!v.save);
  CHECK_EQ(v.message, std::wstring(L"ALREADY USED BY STOP RECORDING."));
  CHECK_EQ(tray.asked, 0);
}

TEST(rebind_replies) {
  const Hotkey q{MOD_CONTROL | MOD_SHIFT, 'Q'};
  FakeTray ok{kTryHotkeyOk};
  RebindVerdict v = decide_rebind(default_keys(), HotkeyAction::Region, q, ok.fn());
  CHECK(v.save);
  CHECK(v.message.empty());
  CHECK_EQ(ok.asked, 1);

  FakeTray in_use{kTryHotkeyInUse};
  v = decide_rebind(default_keys(), HotkeyAction::Region, q, in_use.fn());
  CHECK(v.save);  // javil still takes the key: its listener catches it
  CHECK_EQ(v.message, std::wstring(L"ANOTHER APP ALSO USES THIS KEY. BOTH MAY REACT."));

  FakeTray refused{kTryHotkeyNotAllowed};
  v = decide_rebind(default_keys(), HotkeyAction::Region, q, refused.fn());
  CHECK(!v.save);
  CHECK_EQ(v.message, std::wstring(L"THAT KEY CAN'T BE A HOTKEY. PICK ANOTHER."));

  FakeTray dead{LRESULT{0}};  // the send failed or timed out
  v = decide_rebind(default_keys(), HotkeyAction::Region, q, dead.fn());
  CHECK(!v.save);
  CHECK_EQ(v.message, std::wstring(L"JAVIL DID NOT ANSWER. KEY NOT SAVED. TRY AGAIN."));

  FakeTray odd{LRESULT{77}};
  CHECK(!decide_rebind(default_keys(), HotkeyAction::Region, q, odd.fn()).save);
}

TEST(rebind_without_tray_saves) {
  FakeTray none{std::nullopt};
  RebindVerdict v = decide_rebind(default_keys(), HotkeyAction::Window, {MOD_CONTROL | MOD_ALT, 'W'}, none.fn());
  CHECK(v.save);
  CHECK_EQ(v.message, std::wstring(L"JAVIL IS NOT RUNNING. KEY SAVED, ACTIVE ON NEXT START."));
}

TEST(rebind_clear_and_own_key) {
  FakeTray tray{kTryHotkeyInUse};
  RebindVerdict v = decide_rebind(default_keys(), HotkeyAction::Stop, Hotkey{}, tray.fn());
  CHECK(v.save);  // clearing needs nothing registered
  CHECK(v.message.empty());
  CHECK_EQ(tray.asked, 0);
  // Its own current key is not a conflict; the tray (which holds it) answers OK.
  FakeTray ok{kTryHotkeyOk};
  CHECK(decide_rebind(default_keys(), HotkeyAction::Region, {MOD_ALT | MOD_SHIFT, 'R'}, ok.fn()).save);
}

TEST(rebind_messages_fit_the_slot) {
  for (const wchar_t* m : {L"JAVIL IS NOT RUNNING. KEY SAVED, ACTIVE ON NEXT START.",
                           L"JAVIL DID NOT ANSWER. KEY NOT SAVED. TRY AGAIN.",
                           L"THAT KEY CAN'T BE A HOTKEY. PICK ANOTHER.", L"ANOTHER APP ALSO USES THIS KEY. BOTH MAY REACT."}) {
    CHECK(std::wstring_view(m).size() <= kKeyMessageChars);
  }
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    std::wstring m = L"ALREADY USED BY " + std::wstring(action_label(HotkeyAction(a))) + L".";
    CHECK(m.size() <= kKeyMessageChars);
  }
}

TEST(fps_radios_keep_saved_value) {
  CHECK(fps_radio_values({24, 30, 60}, 60) == std::vector<int>{24, 30, 60});
  CHECK(fps_radio_values({24, 30, 60}, 120) == std::vector<int>{24, 30, 60, 120});  // never rewrite settings
  CHECK(fps_radio_values({24, 30, 60, 120}, 30) == std::vector<int>{24, 30, 60, 120});
}

TEST(elide_left_keeps_the_tail) {
  CHECK_EQ(elide_left(L"C:\\Videos\\javil", 26), std::wstring(L"C:\\Videos\\javil"));
  CHECK_EQ(elide_left(L"C:\\Users\\user\\Videos\\javil", 20), std::wstring(L"...\\Videos\\javil"));
  // No separator in the kept tail: cut mid-name.
  CHECK_EQ(elide_left(L"C:\\abcdefghijklmnopqrstuvwxyz", 10), std::wstring(L"...tuvwxyz"));
  CHECK(elide_left(L"C:\\Users\\user\\a-very-long-folder-name\\clips", 26).size() <= 26);
}

TEST(app_choice_labels) {
  CHECK_EQ(app_choice_label(L"", 38), std::wstring(L"RECORDED WINDOW'S APP"));
  CHECK_EQ(app_choice_label(L"spotify.exe", 38), std::wstring(L"spotify.exe"));
  CHECK_EQ(app_choice_label(L"averyveryverylongname.exe", 12), std::wstring(L"averyvery..."));
}

TEST(app_choices_label_for_none_one_and_many) {
  CHECK_EQ(app_choices_label({}, 38), std::wstring(L"NO PROGRAMS"));
  CHECK_EQ(app_choices_label({kRecordedWindowApp}, 38), std::wstring(L"RECORDED WINDOW'S APP"));
  CHECK_EQ(app_choices_label({L"spotify.exe"}, 38), std::wstring(L"spotify.exe"));
  CHECK_EQ(app_choices_label({L"spotify.exe", L"vlc.exe"}, 38), std::wstring(L"spotify.exe + 1 MORE"));
  CHECK_EQ(app_choices_label({kRecordedWindowApp, L"a.exe", L"b.exe"}, 38),
           std::wstring(L"RECORDED WINDOW'S APP + 2 MORE"));
  CHECK(app_choices_label({kRecordedWindowApp, L"a.exe"}, 24) == L"WINDOW'S APP + 1 MORE");  // too long in full
  CHECK(app_choices_label({kRecordedWindowApp, L"a", L"b", L"c", L"d", L"e", L"f", L"g"}, 24).size() <= 24);
  // The first name is cut so the whole label fits.
  const std::wstring cut = app_choices_label({L"averyveryverylongname.exe", L"b.exe", L"c.exe"}, 20);
  CHECK_EQ(cut.size(), size_t(20));
  CHECK(cut.substr(cut.size() - 9) == L" + 2 MORE");
  CHECK(cut.find(L"...") != std::wstring::npos);
  for (size_t n = 0; n <= 8; ++n) {
    std::vector<std::wstring> v;
    for (size_t i = 0; i < n; ++i) v.push_back(i == 0 ? L"averyveryverylongprogramname.exe" : L"x" + std::to_wstring(i) + L".exe");
    CHECK(app_choices_label(v, panel::kPickerChars).size() <= panel::kPickerChars);
  }
}

TEST(app_picker_entries_rows_and_ticks) {
  const std::vector<std::wstring> playing{L"firefox.exe", L"spotify.exe"};
  // Nothing ticked: the recorded window's app, then what plays.
  CHECK((app_picker_entries(playing, {}) ==
         std::vector<std::wstring>{kRecordedWindowApp, L"firefox.exe", L"spotify.exe"}));
  // Ticked ones come first (after the window entry), including one that is not playing; nothing twice.
  const std::vector<std::wstring> ticked{L"vlc.exe", L"spotify.exe"};
  const auto entries = app_picker_entries(playing, ticked);
  CHECK((entries == std::vector<std::wstring>{kRecordedWindowApp, L"spotify.exe", L"vlc.exe", L"firefox.exe"}));
  CHECK((app_picker_rows(entries, ticked) ==
         std::vector<std::wstring>{L"[ ] RECORDED WINDOW'S APP", L"[x] spotify.exe", L"[x] vlc.exe", L"[ ] firefox.exe"}));
  const std::vector<std::wstring> with_window{kRecordedWindowApp};
  CHECK(app_picker_rows(app_picker_entries({}, with_window), with_window)[0] == L"[x] RECORDED WINDOW'S APP");
  CHECK_EQ(std::wstring(kNoAppsNote), std::wstring(L"NO APPS PLAYING SOUND RIGHT NOW."));
  CHECK_EQ(std::wstring(kMaxAppsNote), std::wstring(L"UP TO 8 PROGRAMS."));
}

TEST(app_picker_toggle_and_limit) {
  AppToggle t = app_picker_toggle({}, L"vlc.exe");
  CHECK(!t.refused);
  CHECK((t.ticked == std::vector<std::wstring>{L"vlc.exe"}));
  t = app_picker_toggle(t.ticked, kRecordedWindowApp);  // the window entry sorts first
  CHECK((t.ticked == std::vector<std::wstring>{kRecordedWindowApp, L"vlc.exe"}));
  t = app_picker_toggle(t.ticked, L"a.exe");
  CHECK((t.ticked == std::vector<std::wstring>{kRecordedWindowApp, L"a.exe", L"vlc.exe"}));
  t = app_picker_toggle(t.ticked, L"vlc.exe");  // untick
  CHECK(!t.refused);
  CHECK((t.ticked == std::vector<std::wstring>{kRecordedWindowApp, L"a.exe"}));
  t = app_picker_toggle({kRecordedWindowApp}, kRecordedWindowApp);  // untick everything: allowed
  CHECK(!t.refused && t.ticked.empty());

  std::vector<std::wstring> eight;
  for (size_t i = 0; i < kMaxAppExes; ++i) eight.push_back(L"p" + std::to_wstring(i) + L".exe");
  t = app_picker_toggle(eight, L"extra.exe");  // a 9th tick is refused and changes nothing
  CHECK(t.refused);
  CHECK(t.ticked == eight);
  t = app_picker_toggle(eight, L"p3.exe");  // unticking at the limit still works
  CHECK(!t.refused);
  CHECK_EQ(t.ticked.size(), kMaxAppExes - 1);
}

TEST(app_picker_note_is_always_one_line) {
  CHECK_EQ(std::wstring(app_picker_note(true, false)), std::wstring(kAppsHintNote));
  CHECK_EQ(std::wstring(app_picker_note(false, false)), std::wstring(kNoAppsNote));
  CHECK_EQ(std::wstring(app_picker_note(false, true)), std::wstring(kMaxAppsNote));
  CHECK_EQ(std::wstring(app_picker_note(true, true)), std::wstring(kMaxAppsNote));
}

TEST(apply_app_choice_on_close) {
  auto s = default_settings();
  set_app_sound(s, true);
  CHECK(!apply_app_choice(s, {kRecordedWindowApp}));  // the same choice: nothing changed
  CHECK(apply_app_choice(s, {kRecordedWindowApp, L"a.exe"}));
  CHECK((s.app_exes == std::vector<std::wstring>{kRecordedWindowApp, L"a.exe"}));
  CHECK(s.app_sound);
  CHECK(apply_app_choice(s, {}));  // everything unticked: APPLICATION SOUND turns off
  CHECK(s.app_exes.empty());
  CHECK(!s.app_sound);
  CHECK(!apply_app_choice(s, {}));  // no change
  s.app_sound = false;
  apply_app_choice(s, {L"b.exe"});  // ticking programs does not turn APPLICATION SOUND on by itself
  CHECK(!s.app_sound);
  CHECK((s.app_exes == std::vector<std::wstring>{L"b.exe"}));
}

TEST(exe_names_normalised) {
  CHECK(normalize_exe_names({L"C:\\Program Files\\Spotify\\Spotify.exe", L"C:\\x\\firefox.exe",
                             L"C:\\y\\FIREFOX.EXE", L"C:\\tools\\javil.exe", L"", L"C:\\z\\Discord.exe"}) ==
        std::vector<std::wstring>{L"discord.exe", L"firefox.exe", L"spotify.exe"});
}

TEST(bitrate_mb_per_minute) {
  CHECK_EQ(bitrate_mb_per_minute(5), 40);    // 37.5, nearest 5
  CHECK_EQ(bitrate_mb_per_minute(10), 75);
  CHECK_EQ(bitrate_mb_per_minute(15), 110);  // 112.5, nearest 10 from 100 up
  CHECK_EQ(bitrate_mb_per_minute(25), 190);  // 187.5
  CHECK_EQ(bitrate_mb_per_minute(40), 300);
  CHECK_EQ(bitrate_mb_per_minute(100), 750);
  CHECK_EQ(bitrate_mb_per_minute(15, 1), 110);
  CHECK_EQ(bitrate_mb_per_minute(15, 0), 110);
  CHECK_EQ(bitrate_mb_per_minute(15, 6), 120);  // 112.5, and 1.44 for each track after the first
}

TEST(bitrate_bands) {
  CHECK(std::wstring(bitrate_band(5)) == L"DESKTOP AND SLIDES");
  CHECK(std::wstring(bitrate_band(10)) == L"DESKTOP AND SLIDES");
  CHECK(std::wstring(bitrate_band(15)) == L"EVERYDAY RECORDING");
  CHECK(std::wstring(bitrate_band(20)) == L"EVERYDAY RECORDING");
  CHECK(std::wstring(bitrate_band(25)) == L"GOOD FOR MOST GAMES");
  CHECK(std::wstring(bitrate_band(35)) == L"GOOD FOR MOST GAMES");
  CHECK(std::wstring(bitrate_band(40)) == L"FAST GAMES");
  CHECK(std::wstring(bitrate_band(60)) == L"FAST GAMES");
  CHECK(std::wstring(bitrate_band(65)) == L"NEAR LOSSLESS");
  CHECK(std::wstring(bitrate_band(100)) == L"NEAR LOSSLESS");
}

TEST(resolution_radio_order) {
  CHECK(resolution_text(resolution_at(0)) == L"ORIGINAL");
  CHECK(resolution_text(resolution_at(5)) == L"480P");
  CHECK_EQ(resolution_index(ResolutionCap::P1080), 3);
}

TEST(keys_not_held_from_the_tray_reply) {
  auto k = default_keys();
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000007F), true), 0u);                     // all held (screenshot, GIF and SAVE REPLAY included)
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000007B), true), 1u << int(HotkeyAction::Window));  // Window taken elsewhere
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000006F), true), 1u << int(HotkeyAction::Screenshot));  // Print Screen taken
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000005F), true), 1u << int(HotkeyAction::Gif));  // Alt+Shift+G taken
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000003F), true), 1u << int(HotkeyAction::SaveReplay));  // Alt+Shift+F10 taken
  CHECK_EQ(keys_not_held(k, LRESULT(0x0000000B), true), 0u);  // no valid bit: no answer (failed send), say nothing
  CHECK_EQ(keys_not_held(k, 0, true), 0u);
  k[int(HotkeyAction::Window)] = Hotkey{};                               // unbound: nothing to hold
  CHECK_EQ(keys_not_held(k, LRESULT(0x80000000), true), 0x7Fu & ~(1u << int(HotkeyAction::Window)));
}

TEST(keys_not_held_ignores_save_replay_when_off) {
  auto k = default_keys();
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000003F), false), 0u);  // SAVE REPLAY not held, but replay is off
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000003F), true), 1u << int(HotkeyAction::SaveReplay));
  CHECK_EQ(keys_not_held(k, LRESULT(0x8000007B), false), 1u << int(HotkeyAction::Window));  // others still count
}

TEST(keys_in_use_message) {
  CHECK(keys_in_use_message(0).empty());
  CHECK(keys_in_use_message(1u << int(HotkeyAction::Window)) == L"RECORD WINDOW: IN USE BY ANOTHER APP. PICK ANOTHER.");
  CHECK(keys_in_use_message(1u << int(HotkeyAction::Region)) == L"RECORD REGION: IN USE BY ANOTHER APP. PICK ANOTHER.");
  // Too long with the advice: the shorter form.
  CHECK(keys_in_use_message(1u << int(HotkeyAction::DesktopRegion)) == L"RECORD DESKTOP REGION: IN USE BY ANOTHER APP.");
  CHECK(keys_in_use_message(1u << int(HotkeyAction::FullScreen)) == L"RECORD FULL SCREEN: IN USE BY ANOTHER APP.");
  CHECK(keys_in_use_message(0x5) == L"2 KEYS IN USE BY ANOTHER APP. PICK OTHERS.");
  for (uint32_t m = 1; m < 16; ++m) CHECK(keys_in_use_message(m).size() <= kKeyMessageChars);
}

TEST(device_label_cuts) {
  CHECK_EQ(device_label(L"Microphone Array (Realtek(R) Audio)", 20), std::wstring(L"MICROPHONE ARRAY..."));
  CHECK_EQ(device_label(L"USB Mic", 20), std::wstring(L"USB MIC"));
  CHECK_EQ(device_label(L"Exactly Twenty Chars!", 21), std::wstring(L"EXACTLY TWENTY CHARS!"));
  CHECK_EQ(device_label(L"Averyverylongname", 10), std::wstring(L"AVERYVE..."));
  CHECK_EQ(device_label(L"abcdef", 3), std::wstring(L"..."));
  CHECK_EQ(device_label(L"", 10), std::wstring(L""));
  CHECK(kMicDeviceChars == 38 && kCameraDeviceChars == 29);
}

namespace {

GameRules replay_rules() {
  GameRules r;
  r.folders.push_back({L"c:\\steam\\steamapps\\common\\", GameSource::Steam, false});
  r.folders.push_back({L"d:\\epic\\zeta game\\", GameSource::Epic, true});
  return r;
}

}  // namespace

TEST(replay_rows_sorted_and_tagged) {
  const GameRules r = replay_rules();
  const std::vector<std::wstring> seen = {L"C:\\Steam\\steamapps\\common\\Bravo\\b.exe",
                                          L"D:\\Epic\\Zeta Game\\z.exe",
                                          L"C:\\Steam\\steamapps\\common\\Alpha\\a.exe",
                                          L"E:\\nothing\\tool.exe",  // not a game
                                          L"C:\\Steam\\steamapps\\common\\Gone\\g.exe"};
  const std::vector<std::wstring> added = {L"e:\\mine\\Charlie.exe"};
  const std::vector<std::wstring> excluded = {L"c:\\steam\\steamapps\\common\\gone\\g.exe"};
  const auto rows = replay_game_rows(r, seen, added, excluded);
  CHECK_EQ(rows.size(), size_t(4));
  CHECK_EQ(rows[0].name, std::wstring(L"Alpha"));
  CHECK(rows[0].source == GameSource::Steam && rows[0].detected && !rows[0].added);
  CHECK_EQ(rows[1].name, std::wstring(L"Bravo"));
  CHECK_EQ(rows[2].name, std::wstring(L"Charlie"));
  CHECK(rows[2].source == GameSource::Added && rows[2].added && !rows[2].detected);
  CHECK_EQ(rows[2].path, std::wstring(L"e:\\mine\\Charlie.exe"));
  CHECK_EQ(rows[3].name, std::wstring(L"Zeta Game"));
  CHECK(rows[3].source == GameSource::Epic);
  CHECK(replay_game_rows(r, {}, {}, {}).empty());
}

TEST(replay_rows_added_and_detected_is_one_row) {
  const GameRules r = replay_rules();
  const auto rows = replay_game_rows(r, {L"C:\\Steam\\steamapps\\common\\Alpha\\a.exe"},
                                     {L"c:\\steam\\steamapps\\common\\alpha\\A.EXE"}, {});
  CHECK_EQ(rows.size(), size_t(1));
  CHECK(rows[0].added && rows[0].detected);
}

TEST(replay_rows_added_inside_a_library_counts_as_detected) {
  const GameRules r = replay_rules();
  const std::vector<std::wstring> added = {L"c:\\steam\\steamapps\\common\\Alpha\\a.exe", L"e:\\mine\\Charlie.exe"};
  const auto rows = replay_game_rows(r, {}, added, {});  // never seen running: only the folders say it is a game
  CHECK_EQ(rows.size(), size_t(2));
  CHECK(rows[0].added && rows[0].detected);   // Alpha
  CHECK(rows[1].added && !rows[1].detected);  // Charlie is outside every library
  Settings s;
  s.replay_games = added;
  remove_replay_game(s, rows[0]);
  CHECK(s.replay_games.size() == 1);
  CHECK_EQ(s.replay_excluded.size(), size_t(1));  // excluded too, so the library does not bring it back
}

TEST(replay_rows_a_newly_seen_game_joins_on_the_next_build) {
  const GameRules r = replay_rules();
  std::vector<std::wstring> seen = {L"C:\\Steam\\steamapps\\common\\Alpha\\a.exe"};
  CHECK_EQ(replay_game_rows(r, seen, {}, {}).size(), size_t(1));
  seen.push_back(L"C:\\Steam\\steamapps\\common\\Bravo\\b.exe");  // the tray recognised it since the list was built
  const auto rows = replay_game_rows(r, seen, {}, {});
  CHECK_EQ(rows.size(), size_t(2));
  CHECK(rows[0].name == L"Alpha" && rows[1].name == L"Bravo");
  CHECK(rows[1].detected && !rows[1].added);
}

TEST(replay_remove_detected_excludes) {
  Settings s;
  ReplayGameRow row;
  row.path = L"C:\\Steam\\steamapps\\common\\Alpha\\a.exe";
  row.detected = true;
  remove_replay_game(s, row);
  CHECK_EQ(s.replay_excluded.size(), size_t(1));
  CHECK_EQ(s.replay_excluded[0], row.path);
  remove_replay_game(s, row);  // no duplicate
  CHECK_EQ(s.replay_excluded.size(), size_t(1));
}

TEST(replay_remove_added_drops) {
  Settings s;
  s.replay_games = {L"e:\\mine\\a.exe", L"e:\\mine\\b.exe"};
  ReplayGameRow row;
  row.path = L"E:\\Mine\\A.exe";
  row.added = true;
  remove_replay_game(s, row);
  CHECK_EQ(s.replay_games.size(), size_t(1));
  CHECK_EQ(s.replay_games[0], std::wstring(L"e:\\mine\\b.exe"));
  CHECK(s.replay_excluded.empty());
  // Both added and detected: erased from the added list and excluded.
  s.replay_games = {L"c:\\steam\\steamapps\\common\\alpha\\a.exe"};
  row.path = L"c:\\steam\\steamapps\\common\\alpha\\a.exe";
  row.detected = true;
  remove_replay_game(s, row);
  CHECK(s.replay_games.empty());
  CHECK_EQ(s.replay_excluded.size(), size_t(1));
}

TEST(replay_add_game_clears_exclusion) {
  Settings s;
  s.replay_excluded = {L"E:\\Mine\\A.exe", L"e:\\other.exe"};
  add_replay_game(s, L"e:\\mine\\a.exe");
  CHECK_EQ(s.replay_games.size(), size_t(1));
  CHECK_EQ(s.replay_excluded.size(), size_t(1));
  add_replay_game(s, L"E:\\MINE\\A.EXE");  // already there
  CHECK_EQ(s.replay_games.size(), size_t(1));
}

TEST(replay_custom_starts_at_the_current_length) {
  CHECK_EQ(replay_custom_start(15), 15);
  for (int p : {5, 10, 20}) CHECK_EQ(replay_custom_start(p), p);  // CUSTOM starts at the current length
  CHECK_EQ(replay_custom_start(1), 1);
  CHECK_EQ(replay_custom_start(60), 60);
  CHECK_EQ(replay_custom_start(0), 10);
  CHECK_EQ(replay_custom_start(61), 10);
}

// What the INSTANT REPLAY controls do to settings, through the ini: toggle, CUSTOM stepped to 15, a game added, then
// a detected game removed.
TEST(settings_replay_card_ini_round_trip) {
  auto tmp = javil_test::tmp_path(L"replay_card.ini");
  DeleteFileW(tmp.c_str());
  Settings s = default_settings();
  s.replay = true;
  s.replay_minutes = replay_custom_start(s.replay_minutes);
  s.replay_minutes += 5;
  CHECK_EQ(s.replay_minutes, 15);
  s.replay_excluded = {L"D:\\Lib\\Gone\\g.exe"};
  add_replay_game(s, L"D:\\Lib\\Gone\\g.exe");  // adding takes it off the excluded list
  add_replay_game(s, L"E:\\Mine\\m.exe");
  ReplayGameRow row;
  row.path = L"E:\\Mine\\m.exe";
  row.added = true;
  remove_replay_game(s, row);
  CHECK(save_settings(tmp, s));
  const Settings r = load_settings(tmp);
  CHECK(r.replay);
  CHECK_EQ(r.replay_minutes, 15);
  CHECK((r.replay_games == std::vector<std::wstring>{L"D:\\Lib\\Gone\\g.exe"}));
  CHECK(r.replay_excluded.empty());
  DeleteFileW(tmp.c_str());
}

TEST(replay_list_select_and_scroll_bounds) {
  ReplayListPos p{0, 0};
  p = replay_list_select(p, 6, 4, 1);  // down within the window
  CHECK(p.sel == 1 && p.top == 0);
  p = replay_list_select(p, 6, 4, 9);  // past the end: last row, window scrolled to it
  CHECK(p.sel == 5 && p.top == 2);
  p = replay_list_select(p, 6, 4, -9);
  CHECK(p.sel == 0 && p.top == 0);
  p = replay_list_scroll({0, 0}, 6, 4, 1);  // the selection stays visible
  CHECK(p.sel == 1 && p.top == 1);
  p = replay_list_scroll(p, 6, 4, 9);
  CHECK(p.top == 2 && p.sel == 2);
  p = replay_list_scroll(p, 6, 4, -9);
  CHECK(p.top == 0 && p.sel == 2);
  p = replay_list_select({3, 2}, 0, 4, 1);  // empty list
  CHECK(p.sel == 0 && p.top == 0);
  p = replay_list_scroll({3, 2}, 2, 4, 1);  // fewer rows than fit
  CHECK(p.sel == 1 && p.top == 0);
}

TEST(replay_list_after_rebuild_follows_the_games_by_path) {
  const auto row = [](const wchar_t* path) {
    ReplayGameRow r;
    r.path = path;
    return r;
  };
  const std::vector<ReplayGameRow> old_rows = {row(L"C:\\g\\a.exe"), row(L"C:\\g\\c.exe"), row(L"C:\\g\\d.exe"),
                                              row(L"C:\\g\\e.exe"), row(L"C:\\g\\f.exe"), row(L"C:\\g\\g.exe")};
  // Two games arrive above the window: the selection (e) and the first visible row (c) keep their games.
  std::vector<ReplayGameRow> grown = {row(L"C:\\g\\0.exe"), row(L"c:\\g\\A.exe"), row(L"C:\\g\\b.exe")};
  grown.insert(grown.end(), old_rows.begin() + 1, old_rows.end());
  const ReplayListPos p = replay_list_after_rebuild(old_rows, grown, {3, 1}, 4);
  CHECK_EQ(p.sel, 5);  // e
  CHECK_EQ(p.top, 3);  // c
  // The selected game is gone: the same row number, in range.
  std::vector<ReplayGameRow> shrunk(old_rows.begin(), old_rows.begin() + 2);
  const ReplayListPos q = replay_list_after_rebuild(old_rows, shrunk, {4, 2}, 4);
  CHECK_EQ(q.sel, 1);
  CHECK_EQ(q.top, 0);
  const ReplayListPos e = replay_list_after_rebuild(old_rows, {}, {4, 2}, 4);  // nothing left
  CHECK_EQ(e.sel, 0);
  CHECK_EQ(e.top, 0);
  CHECK(row(L"x") == row(L"x") && !(row(L"x") == row(L"y")));
}

TEST(mic_level_text_only_while_listening) {
  CHECK(mic_level_text(false, true, 1.0f) == L"OFF");
  CHECK(mic_level_text(true, false, 1.0f) == L"--");
  CHECK(mic_level_text(true, true, 1.0f) == L"0 DB");
  CHECK(mic_level_text(true, true, 0.0f) == L"-60 DB");
  CHECK(mic_level_text(true, true, 0.5f) == L"-30 DB");
  CHECK(mic_level_text(true, true, 7.0f) == L"0 DB");  // out of range is clamped
}
TEST(replay_dot_rows_follow_the_bitrate) {
  CHECK_EQ(replay_dot_rows(5), 1);
  CHECK_EQ(replay_dot_rows(15), 1);
  CHECK_EQ(replay_dot_rows(50), 3);
  CHECK_EQ(replay_dot_rows(100), 6);
  CHECK_EQ(replay_dot_rows(1000), 6);
}
TEST(key_text_shortens_only_when_it_must) {
  const Hotkey f10{MOD_ALT | MOD_SHIFT, VK_F10}, all{MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN, VK_SCROLL};
  CHECK(replay_key_short(f10) == L"A+S+F10");
  CHECK(replay_key_short({}) == L"NONE");
  CHECK(replay_key_short({0, VK_F9}) == L"F9");
  CHECK(key_text(f10, 18) == L"ALT+SHIFT+F10");
  CHECK(key_text({MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F12}, 18) == L"CTRL+ALT+SHIFT+F12");
  CHECK(key_text(all, 18) == L"C+A+S+W+SCROLLLOCK");
  CHECK(key_text(all, 12).size() <= 12);
}

TEST(replay_dots_stay_inside) {
  constexpr int w = 484, h = 31;
  auto lit = [&](int x, int y, const std::vector<uint8_t>& c) { return c[size_t(y * w + x)] != 0; };
  const auto all = replay_dots(w, h, 60, 6);
  CHECK_EQ(all.size(), size_t(w * h));
  CHECK_EQ(std::count(all.begin(), all.end(), uint8_t(1)), 60 * 6 * 21);  // 5 x 5 without corners, none cut or joined
  const auto none = replay_dots(w, h, 0, 6);
  CHECK_EQ(std::count(none.begin(), none.end(), uint8_t(1)), 60 * 6);
  const auto ten = replay_dots(w, h, 10, 1);  // the last ten minutes, on the bottom row
  CHECK_EQ(std::count(ten.begin(), ten.end(), uint8_t(1)), 10 * 21 + 350);
  CHECK(lit(5 + 59 * 8 + 2, 28, ten) && lit(5 + 50 * 8 - 2, 28, ten) && !lit(5 + 49 * 8 + 1, 28, ten));
}
