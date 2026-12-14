#pragma once
// Instant replay's game detection, Win32 side. Game processes are only ever opened with
// PROCESS_QUERY_LIMITED_INFORMATION (to read the image path); the tray waits on a game with SYNCHRONIZE only.
#include <cstdint>
#include <optional>
#include <string>

#include "core/game_detect.h"
#include "core/settings.h"

namespace javil {

// The library folders of Steam, Epic, GOG, Xbox and Battle.net installs, plus the added and excluded paths.
GameRules build_game_rules(const Settings& s);

struct FrontGame {
  uint32_t pid = 0;
  std::wstring path;  // the exe's full path
  std::wstring name;  // game_display_name
};
// The foreground window's process, when it is a recognised game.
std::optional<FrontGame> poll_front(const GameRules& rules);

}  // namespace javil
