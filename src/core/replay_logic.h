#pragma once
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/resolution.h"
#include "core/settings.h"

namespace javil {

inline constexpr int kReplayPresets[3] = {5, 10, 20};
inline constexpr int kReplayMinMinutes = 1, kReplayMaxMinutes = 60, kReplayDefaultMinutes = 10;

int clamp_replay_minutes(int m);  // outside 1-60 gives 10
bool is_replay_preset(int m);     // 5, 10 or 20

// Bytes on disk for `minutes` at this video bitrate: (bitrate + 192 kbps of audio) / 8 per second.
uint64_t replay_estimate_bytes(int bitrate_mbps, int minutes);
// "ABOUT 3.8 GB ON DISK" (GB = 1e9, one decimal); under 1 GB (as rounded to MB) "ABOUT 850 MB ON DISK" (MB = 1e6).
std::wstring replay_estimate_label(uint64_t bytes);

bool replay_start_space_ok(uint64_t free_bytes, uint64_t estimate);  // free >= 2 * estimate + 1 GB
// A save writes the cut beside the buffer (which keeps growing, and the pacer stops at 200 MiB free) while the clip
// goes to the save folder: the buffer drive needs cut + 200 MiB + 256 MiB, the save drive cut + 256 MiB, and one
// drive holding both needs the sum (`save_free` is then ignored).
bool replay_save_space_ok(uint64_t buffer_free, uint64_t save_free, bool same_volume, uint64_t cut_bytes);

// The settings a replay session records with. GAMES: the game window's own sound (by its pid), no system sound.
// DESKTOP: all system sound, no per-app sound. Both: the microphone only with replay_mic; the rest is copied.
Settings replay_sound_settings(const Settings& s, bool desktop);

// The replay loop waits on {game, ended, window lost, save done} (the game slot left out in desktop mode) and then on
// the message queue. Maps what MsgWaitForMultipleObjectsEx returned (minus WAIT_OBJECT_0) to a slot of the full
// four-slot list (0 game, 1 ended, 2 lost, 3 save done), kReplayWaitMessage for the queue, or -1 for anything else
// (timeout, failure).
inline constexpr int kReplayWaitSlots = 4, kReplayWaitMessage = kReplayWaitSlots;
int replay_wait_slot(uint32_t signalled, bool has_game);

// The argument after `--replay`: "desktop" (the main monitor, no game), "auto" or a game's process id (decimal, not 0).
// "auto" is the third mode (the main monitor, or a game's window while one is in front).
struct ReplayArg {
  ReplayMode mode = ReplayMode::Games;
  uint32_t pid = 0;  // 0 unless a game's pid
};
std::optional<ReplayArg> parse_replay_arg(std::wstring_view arg);

// --replay-test's mode options: which of them were given, for the mode they go with. GAMES needs --pid and takes
// nothing else; DESKTOP takes --monitor and --exclude-pid, never --pid; AUTO takes --exclude-pid, and --pid together
// with --game-at (both or neither), and --desktop-at. --desktop and --auto never together.
struct ReplayTestFlags {
  bool desktop = false, autom = false;
  bool pid = false, monitor = false, exclude_pid = false, game_at = false, desktop_at = false;
};
bool replay_test_flags_ok(const ReplayTestFlags& f);
// A --replay-test time in seconds: a decimal number from 0 to 4 hours, nothing after it.
std::optional<double> parse_replay_seconds(std::wstring_view s);

// "REPLAY ON — <game>", cut with "..." so it fits the tray tooltip (127 characters).
std::wstring replay_tooltip_on(std::wstring_view game);
// "REPLAY CAN'T CAPTURE <game>", cut the same way (never in the middle of a surrogate pair).
std::wstring replay_tooltip_cant_capture(std::wstring_view game);
std::wstring replay_tooltip_desktop();  // INSTANT REPLAY: DESKTOP
std::wstring replay_tooltip_auto(bool game);  // INSTANT REPLAY: AUTO (GAME) / AUTO (DESKTOP)

// The AUTO child's switching rule, kept pure. Feed it every new request from the tray (a game pid, 0 for none) and,
// on a timer, nothing (nullopt): it says whether to start filming the game's window or the desktop. `alive` is whether
// the requested process still runs and `window_found` whether its window could be captured just now.
inline constexpr ULONGLONG kAutoRetryMs = 10'000;  // a game whose window is not capturable yet is retried this long
enum class AutoStep { None, FilmGame, FilmDesktop };
struct AutoTarget {
  uint32_t requested = 0;   // the latest request (0 = desktop)
  uint32_t filming = 0;     // the game being filmed (0 = desktop)
  ULONGLONG deadline = 0;   // the retry for `requested` ends here
  bool given_up = false;    // the retry window passed; wait for the next request
};
AutoStep auto_step(AutoTarget& t, std::optional<uint32_t> requested, bool requested_alive, bool window_found,
                   ULONGLONG now);

}  // namespace javil
