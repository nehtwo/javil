#pragma once
// Pure string logic for recognising games from their exe path. No registry, file or process calls.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace javil {

enum class GameSource { Steam, Epic, Gog, Xbox, BattleNet, Riot, Roblox, Added };
std::wstring_view game_source_label(GameSource s);  // STEAM EPIC GOG XBOX BATTLE.NET RIOT ROBLOX ADDED

struct LibraryFolder {
  std::wstring path;  // normalised: lower case, '\\', trailing '\\'
  GameSource source;
  bool per_game = false;  // one game's install folder (Epic, GOG, Battle.net, Riot), not a library root
};

// Steam libraryfolders.vdf text: each "path" value + "\steamapps\common\", normalised.
std::vector<std::wstring> steam_library_paths(std::wstring_view vdf);
// Epic .item manifest JSON text: its "InstallLocation" (unescaped, normalised), or empty.
std::wstring epic_install_location(std::wstring_view item_json);
// Riot *.product_settings.yaml text: its product_install_full_path (normalised), or empty.
std::wstring riot_install_location(std::wstring_view product_settings_yaml);
std::wstring normalize_dir(std::wstring_view path);  // lower case, '/'->'\\', trailing '\\'
std::wstring normalize_exe(std::wstring_view path);  // lower case, '/'->'\\'
// What tells one game from another: its normalised exe path. Roblox moves to a new folder with every update, so its file
// name alone.
std::wstring game_key(std::wstring_view exe_path);

struct GameRules {
  std::vector<LibraryFolder> folders;           // normalised dirs
  std::vector<std::wstring> added, excluded;    // full exe paths, any case
};
// Launchers and javil.exe never count; then added wins, then excluded loses, then library folders (redistributables
// below a library folder never count) and Roblox's player, wherever it is.
std::optional<GameSource> classify_game(const GameRules& r, std::wstring_view exe_path);
// The folder under the library root ("...\common\Some Game\bin\game.exe" -> "Some Game"); for Added, the file
// name without ".exe". Roblox is "Roblox".
std::wstring game_display_name(const GameRules& r, std::wstring_view exe_path);

// A program with a window open.
struct RunningApp {
  uint32_t pid = 0;
  std::wstring path;  // the exe's full path
};
// The name of the game being played, or empty: `tracked` (the process instant replay follows, 0: none) while it is one
// of the running games, else the first game of `apps`, which come front to back.
std::wstring playing_game(const GameRules& r, const std::vector<RunningApp>& apps, uint32_t tracked);

// replay_seen.txt: one path per line, blank lines and case-insensitive duplicates dropped.
std::vector<std::wstring> parse_seen(std::wstring_view text);

}  // namespace javil
