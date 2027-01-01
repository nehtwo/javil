#pragma once
// Instant replay's game detection, Win32 side. Game processes are only ever opened with
// PROCESS_QUERY_LIMITED_INFORMATION (to read the image path); the tray waits on a game with SYNCHRONIZE only.
#include <cstdint>
#include <optional>
#include <string>

#include "core/game_detect.h"
#include "core/selection.h"
#include "core/settings.h"

namespace javil {

// The library folders of Steam, Epic, GOG, Xbox and Battle.net installs, plus the added and excluded paths.
GameRules build_game_rules(const Settings& s);

struct FrontGame {
  uint32_t pid = 0;
  std::wstring path;  // the exe's full path
  std::wstring name;  // game_display_name
};
// The full path of a process's exe, or empty. Opened with PROCESS_QUERY_LIMITED_INFORMATION only.
std::wstring exe_path_of(uint32_t pid);
// The game's name (game_display_name) when the process is a recognised game, else empty.
std::wstring game_of_process(const GameRules& rules, uint32_t pid);
// The same for the program whose window is on top at a point of the screen. javil's own windows, click-through overlays
// and minimised or hidden windows are looked through; a window that is no game means no game, whatever is behind it.
std::wstring game_at_point(const GameRules& rules, PointI p);
// The foreground window's process, when it is a recognised game.
std::optional<FrontGame> poll_front(const GameRules& rules);
// playing_game() over the programs that have a window open, minimised ones included.
std::wstring find_playing_game(const GameRules& rules, uint32_t tracked);

}  // namespace javil
