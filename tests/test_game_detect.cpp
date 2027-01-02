#include "check.h"
#include "core/game_detect.h"

using namespace javil;

static GameRules rules() {
  GameRules r;
  r.folders.push_back({L"c:\\program files (x86)\\steam\\steamapps\\common\\", GameSource::Steam});
  r.folders.push_back({L"d:\\games\\", GameSource::Gog});
  r.folders.push_back({L"d:\\xboxgames\\", GameSource::Xbox});
  return r;
}

TEST(steam_vdf_paths) {
  const wchar_t* vdf =
      L"\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n"
      L"\t\t\"label\"\t\t\"\"\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:/Lib\"\n\t}\n}\n";
  auto p = steam_library_paths(vdf);
  CHECK_EQ(p.size(), (size_t)2);
  CHECK(p[0] == L"c:\\program files (x86)\\steam\\steamapps\\common\\");
  CHECK(p[1] == L"d:\\lib\\steamapps\\common\\");
}

TEST(steam_vdf_garbage_is_empty) {
  CHECK(steam_library_paths(L"").empty());
  CHECK(steam_library_paths(L"not a vdf { } \"x\" \"y\"").empty());
  CHECK(steam_library_paths(L"\"path\"").empty());
  CHECK(steam_library_paths(L"\"path\" \"unterminated").empty());
}

TEST(epic_manifest_install_location) {
  const wchar_t* j = L"{\n \"FormatVersion\": 0,\n \"InstallLocation\": \"D:\\\\Epic\\\\Some Game\",\n \"X\": 1}";
  CHECK(epic_install_location(j) == L"d:\\epic\\some game\\");
  CHECK(epic_install_location(L"{\"InstallLocation\":\"D:\\/Epic\\/G\"}") == L"d:\\epic\\g\\");
}

TEST(epic_manifest_missing_key) {
  CHECK(epic_install_location(L"{\"AppName\": \"x\"}").empty());
  CHECK(epic_install_location(L"").empty());
}

TEST(classify_under_library) {
  auto r = rules();
  auto s = classify_game(r, L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Some Game\\bin\\game.exe");
  CHECK(s.has_value());
  CHECK(*s == GameSource::Steam);
  auto g = classify_game(r, L"d:\\games\\other\\o.exe");
  CHECK(g.has_value());
  CHECK(*g == GameSource::Gog);
}

TEST(classify_case_and_slashes) {
  auto r = rules();
  auto s = classify_game(r, L"D:/GAMES/Other/O.EXE");
  CHECK(s.has_value());
  CHECK(*s == GameSource::Gog);
}

TEST(classify_excluded_loses) {
  auto r = rules();
  r.excluded.push_back(L"D:/Games/Other/O.exe");
  CHECK(!classify_game(r, L"d:\\games\\other\\o.exe").has_value());
  CHECK(classify_game(r, L"d:\\games\\other\\p.exe").has_value());
}

TEST(classify_added_wins_anywhere) {
  auto r = rules();
  r.added.push_back(L"E:\\Stuff\\Tool.exe");
  auto s = classify_game(r, L"e:\\stuff\\tool.exe");
  CHECK(s.has_value());
  CHECK(*s == GameSource::Added);
  CHECK(!classify_game(r, L"e:\\stuff\\other.exe").has_value());
}

TEST(classify_launcher_never) {
  auto r = rules();
  const wchar_t* names[] = {
      L"c:\\program files (x86)\\steam\\steamapps\\common\\steam.exe", L"d:\\games\\steamwebhelper.exe",
      L"d:\\games\\EpicGamesLauncher.exe", L"d:\\games\\epicwebhelper.exe", L"d:\\games\\battle.net.exe",
      L"d:\\games\\battle.net\\agent.exe", L"d:\\games\\galaxyclient.exe", L"d:\\games\\GalaxyClient Helper.exe",
      L"d:\\xboxgames\\xboxpcapp.exe", L"d:\\xboxgames\\xboxapp.exe", L"d:\\games\\GamingServicesNet.exe",
      L"d:\\games\\javil.exe"};
  for (auto n : names) CHECK(!classify_game(r, n).has_value());
  // a launcher never records even when added
  r.added.push_back(L"d:\\games\\steam.exe");
  CHECK(!classify_game(r, L"d:\\games\\steam.exe").has_value());
  // agent.exe elsewhere is a normal exe
  CHECK(classify_game(r, L"d:\\games\\some game\\agent.exe").has_value());
}

TEST(classify_redist_never) {
  auto r = rules();
  CHECK(!classify_game(r, L"d:\\games\\g\\_CommonRedist\\vc\\vcredist_x64.exe").has_value());
  CHECK(!classify_game(r, L"d:\\games\\g\\redist\\setup.exe").has_value());
  CHECK(!classify_game(r, L"d:\\games\\g\\DirectX\\dxsetup.exe").has_value());
  CHECK(!classify_game(r, L"d:\\games\\g\\vcredist\\x.exe").has_value());
  CHECK(classify_game(r, L"d:\\games\\redistributable\\x.exe").has_value());
}

TEST(classify_outside_is_nullopt) {
  auto r = rules();
  CHECK(!classify_game(r, L"c:\\windows\\notepad.exe").has_value());
  CHECK(!classify_game(r, L"").has_value());
}

TEST(classify_prefix_not_folder) {
  auto r = rules();
  CHECK(!classify_game(r, L"d:\\gamesx\\a.exe").has_value());
  CHECK(!classify_game(r, L"d:\\games").has_value());
}

TEST(display_name_library_folder) {
  auto r = rules();
  CHECK(game_display_name(r, L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Some Game\\bin\\game.exe") ==
        L"Some Game");
  CHECK(game_display_name(r, L"D:\\XboxGames\\Some Game\\Content\\game.exe") == L"Some Game");
}

TEST(display_name_added) {
  auto r = rules();
  r.added.push_back(L"e:\\stuff\\Tool.exe");
  CHECK(game_display_name(r, L"e:\\stuff\\Tool.exe") == L"Tool");
  CHECK(game_display_name(r, L"e:/stuff/Other.EXE") == L"Other");
}

TEST(seen_parse_dedupes) {
  auto v = parse_seen(L"D:\\A\\a.exe\r\n\r\n  \nd:\\a\\A.EXE\nE:\\b.exe  \r\nD:\\A\\a.exe");
  CHECK_EQ(v.size(), (size_t)2);
  CHECK(v[0] == L"D:\\A\\a.exe");
  CHECK(v[1] == L"E:\\b.exe");
  CHECK(parse_seen(L"").empty());
}

TEST(display_name_per_game_folder) {
  GameRules r;
  r.folders.push_back({L"d:\\games\\some game\\", GameSource::Gog, true});
  CHECK(game_display_name(r, L"D:\\Games\\Some Game\\Binaries\\Win64\\game.exe") == L"Some Game");
  CHECK(game_display_name(r, L"D:\\Games\\Some Game\\game.exe") == L"Some Game");
}

TEST(classify_longest_folder_wins) {
  GameRules r;
  r.folders.push_back({L"d:\\lib\\steamapps\\common\\", GameSource::Steam});
  r.folders.push_back({L"d:\\lib\\steamapps\\common\\gog game\\", GameSource::Gog, true});
  const wchar_t* p = L"D:\\Lib\\steamapps\\common\\GOG Game\\bin\\g.exe";
  auto s = classify_game(r, p);
  CHECK(s.has_value());
  CHECK(*s == GameSource::Gog);
  CHECK(game_display_name(r, p) == L"GOG Game");
  CHECK(game_display_name(r, L"d:\\lib\\steamapps\\common\\Other\\o.exe") == L"Other");
}

TEST(classify_redist_only_below_library) {
  GameRules r;
  r.folders.push_back({L"d:\\redist\\games\\", GameSource::Steam});
  auto s = classify_game(r, L"d:\\redist\\games\\some game\\game.exe");
  CHECK(s.has_value());
  CHECK(*s == GameSource::Steam);
  CHECK(!classify_game(r, L"d:\\redist\\games\\some game\\_commonredist\\x.exe").has_value());
}

TEST(classify_added_beats_excluded) {
  auto r = rules();
  r.added.push_back(L"E:\\Stuff\\Tool.exe");
  r.excluded.push_back(L"e:\\stuff\\tool.exe");
  auto s = classify_game(r, L"e:\\stuff\\tool.exe");
  CHECK(s.has_value());
  CHECK(*s == GameSource::Added);
}

TEST(classify_non_ascii_case) {
  GameRules r;
  r.folders.push_back({normalize_dir(L"D:\\JEUX\\\u00c9T\u00c9\\"), GameSource::Gog});
  auto s = classify_game(r, L"d:\\jeux\\\u00e9t\u00e9\\game.exe");
  CHECK(s.has_value());
  CHECK(*s == GameSource::Gog);
  auto t = classify_game(r, L"D:\\JEUX\\\u00c9T\u00c9\\GAME.EXE");
  CHECK(t.has_value());
}

TEST(riot_product_settings_install_path) {
  const wchar_t* y =
      L"product_install_full_path: \"C:/Riot Games/League of Legends\"\nproduct_install_root: \"C:/Riot Games\"\n";
  CHECK(riot_install_location(y) == L"c:\\riot games\\league of legends\\");
  CHECK(riot_install_location(L"x: 1\r\nproduct_install_full_path: D:/Games/VALORANT\r\n") == L"d:\\games\\valorant\\");
  CHECK(riot_install_location(L"product_install_root: \"C:/Riot Games\"\n").empty());
  CHECK(riot_install_location(L"").empty());
}

TEST(riot_and_league_clients_are_launchers) {
  GameRules r;
  r.folders.push_back({L"c:\\riot games\\league of legends\\", GameSource::Riot, true});
  const auto g = classify_game(r, L"C:\\Riot Games\\League of Legends\\Game\\League of Legends.exe");
  CHECK(g && *g == GameSource::Riot);
  CHECK(!classify_game(r, L"C:\\Riot Games\\League of Legends\\LeagueClient.exe"));
  CHECK(!classify_game(r, L"C:\\Riot Games\\League of Legends\\LeagueClientUx.exe"));
  CHECK(!classify_game(r, L"C:\\Riot Games\\League of Legends\\LeagueClientUxRender.exe"));
  CHECK(!classify_game(r, L"C:\\Riot Games\\Riot Client\\RiotClientServices.exe"));
  CHECK(game_source_label(GameSource::Riot) == L"RIOT");
  CHECK(game_display_name(r, L"C:\\Riot Games\\League of Legends\\Game\\League of Legends.exe") ==
        L"League of Legends");
}

TEST(release_channel_folder_names_the_game_above_it) {
  GameRules r;
  r.folders.push_back({L"c:\\riot games\\valorant\\live\\", GameSource::Riot, true});
  const wchar_t* exe = L"C:\\Riot Games\\VALORANT\\live\\ShooterGame\\Binaries\\Win64\\VALORANT-Win64-Shipping.exe";
  CHECK(game_display_name(r, exe) == L"VALORANT");
}

TEST(playing_game_is_the_tracked_or_the_front_one) {
  GameRules r;
  r.folders = {{L"d:\\steam\\steamapps\\common\\", GameSource::Steam, false}};
  const std::wstring lib = L"D:\\Steam\\steamapps\\common\\";
  const std::vector<RunningApp> apps{{10, L"C:\\Windows\\explorer.exe"},
                                     {20, lib + L"First Game\\first.exe"},
                                     {30, lib + L"Second Game\\bin\\second.exe"}};
  CHECK(playing_game(r, apps, 0) == L"First Game");    // the one nearest the front
  CHECK(playing_game(r, apps, 30) == L"Second Game");  // the one instant replay follows
  CHECK(playing_game(r, apps, 99) == L"First Game");   // that one is gone
  CHECK(playing_game(r, apps, 10) == L"First Game");   // not a game
  r.excluded = {lib + L"First Game\\first.exe"};
  CHECK(playing_game(r, apps, 20) == L"Second Game");
  CHECK(playing_game(r, {{10, L"C:\\Windows\\explorer.exe"}}, 0).empty());
  CHECK(playing_game(r, {}, 0).empty());
}

// Every update of Roblox moves it to a new folder.
TEST(roblox_is_a_game_in_any_folder) {
  const GameRules r = rules();
  for (const wchar_t* p : {L"D:\\Apps\\Roblox\\Versions\\version-0123456789abcdef\\RobloxPlayerBeta.exe",
                           L"c:/program files (x86)/roblox/versions/version-1/ROBLOXPLAYERBETA.EXE"}) {
    const auto s = classify_game(r, p);
    CHECK(s.has_value() && *s == GameSource::Roblox);
    CHECK(game_display_name(r, p) == L"Roblox");
  }
  CHECK(game_source_label(GameSource::Roblox) == L"ROBLOX");
  for (const wchar_t* p : {L"c:\\roblox\\versions\\version-1\\RobloxStudioBeta.exe", L"c:\\roblox\\versions\\version-1\\RobloxCrashHandler.exe",
                           L"c:\\roblox\\versions\\version-1\\RobloxPlayerInstaller.exe"})
    CHECK(!classify_game(r, p).has_value());
}

TEST(roblox_choices_outlast_an_update) {
  const wchar_t* before = L"C:\\Roblox\\Versions\\version-1\\RobloxPlayerBeta.exe";
  const wchar_t* after = L"C:\\Roblox\\Versions\\version-2\\RobloxPlayerBeta.exe";
  GameRules r = rules();
  r.excluded = {before};
  CHECK(!classify_game(r, after).has_value());
  r.added = {before};
  CHECK(classify_game(r, after) == GameSource::Added);
  CHECK(game_display_name(r, after) == L"Roblox");
  CHECK(game_key(before) == game_key(after));
  CHECK(game_key(L"D:/Games/A.exe") == L"d:\\games\\a.exe");  // any other game is its full path
}
