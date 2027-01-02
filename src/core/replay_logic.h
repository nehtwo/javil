#pragma once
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

inline constexpr int kTrackBitsPerSecond = 192'000;  // each sound track
// Bytes on disk for `minutes` at this video bitrate with this many sound tracks: all their bits / 8 per second.
uint64_t replay_estimate_bytes(int bitrate_mbps, int minutes, int tracks = 1);
// "3.8 GB" (GB = 1e9, one decimal); under 1 GB (as rounded to MB) "850 MB" (MB = 1e6).
std::wstring replay_size_text(uint64_t bytes);
// "ABOUT 3.8 GB ON DISK"
std::wstring replay_estimate_label(uint64_t bytes);

bool replay_start_space_ok(uint64_t free_bytes, uint64_t estimate);  // free >= 2 * estimate + 1 GB
// A save writes the cut beside the buffer (which keeps growing, and the pacer stops at 200 MiB free) while the clip
// goes to the save folder: the buffer drive needs cut + 200 MiB + 256 MiB, the save drive cut + 256 MiB, and one
// drive holding both needs the sum (`save_free` is then ignored).
bool replay_save_space_ok(uint64_t buffer_free, uint64_t save_free, bool same_volume, uint64_t cut_bytes);

// The settings a replay session records with. GAMES: the game window's own sound (by its pid), no system sound.
// DESKTOP: all system sound, no per-app sound. With separate_tracks both record all system sound, and the sound groups
// (core/sound_groups.h) split it. The microphone only with replay_mic; the rest is copied.
Settings replay_sound_settings(const Settings& s, bool desktop);
// The sound tracks of a clip made with these settings (the mix, then the separate ones), 0 without sound: of an
// instant replay in its chosen mode, or of a recording.
int sound_track_count(const Settings& s, bool replay);

// The replay loop waits on {game, ended, window lost, save done} (the game slot left out in DESKTOP, and in AUTO while
// no game is held) and then on the message queue. Maps what MsgWaitForMultipleObjectsEx returned (minus
// WAIT_OBJECT_0) to a slot of the full four-slot list (0 game, 1 ended, 2 lost, 3 save done), kReplayWaitMessage for
// the queue, or -1 for anything else (timeout, failure).
inline constexpr int kReplayWaitSlots = 4, kReplayWaitMessage = kReplayWaitSlots;
int replay_wait_slot(uint32_t signalled, bool has_game);

// Which game a clip is of, for its folder: the name, or empty for none.
struct ReplayGame {        // what a save knows about the game
  std::wstring tracked;    // GAMES: the game; AUTO: the one filmed now or last
  bool filming = false;    // AUTO: it is filmed now
  uint64_t ended_ms_ago = 0;  // AUTO, not filming: since it was last filmed
  std::wstring on_screen;  // DESKTOP: the game under the middle of the screen
};
std::wstring replay_clip_game(ReplayMode mode, const ReplayGame& g, uint64_t clip_ms);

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

// "REPLAY ON — <game>", cut with "..." so it fits the tray tooltip (127 characters). `session`: " + whole session" after it.
std::wstring replay_tooltip_on(std::wstring_view game, bool session = false);
// "REPLAY CAN'T CAPTURE <game>", cut the same way (never in the middle of a surrogate pair).
std::wstring replay_tooltip_cant_capture(std::wstring_view game);
std::wstring replay_tooltip_desktop();  // INSTANT REPLAY: DESKTOP
std::wstring replay_tooltip_auto(bool game, bool session = false);  // INSTANT REPLAY: AUTO (GAME) / AUTO (DESKTOP), which no session holds

// The AUTO child's switching rule, kept pure. Feed it every new request from the tray (a game pid, 0 for none) and,
// on a timer, nothing (nullopt): it says whether to start filming the game's window or the desktop. `alive` is whether
// the requested process still runs, `window` its largest capturable window just now (an id, 0 for none), `lost` that
// the filmed window closed, and `framed` that the window being filmed has sent a frame. Times are GetTickCount64().
inline constexpr uint64_t kAutoRetryMs = 10'000;     // a game whose window is not capturable yet is retried this long
inline constexpr uint64_t kAutoFirstFrameMs = 5'000;  // a filmed window that sent no frame by then cannot be captured
inline constexpr uint64_t kAutoMissingMs = 1'000;     // the filmed window missing this long (not closed): the desktop
inline constexpr uint64_t kAutoRecheckMs = 1'500;     // given up on a live game: its windows are looked at this often
enum class AutoStep { None, FilmGame, FilmDesktop };
struct AutoTarget {
  uint32_t requested = 0;      // the latest request (0 = desktop)
  uint32_t filming = 0;        // the game being filmed (0 = desktop)
  uint64_t window = 0;         // the window being filmed, or to film on FilmGame
  uint64_t filmed_at = 0;      // when `window` was asked for; its first frame is due kAutoFirstFrameMs later
  bool framed = false;         // `window` has sent a frame
  bool missing = false;        // `window` is not found any more, since `missing_since`
  uint64_t missing_since = 0;
  uint64_t deadline = 0;       // the retry for `requested` ends here
  bool given_up = false;       // the retry window passed, or a window sent nothing: only slow re-checks
  uint64_t recheck_at = 0;     // given up: the next look
  uint64_t refused = 0;        // a window that sent no frame; not filmed again until the next request
};
AutoStep auto_step(AutoTarget& t, std::optional<uint32_t> requested, bool alive, uint64_t window, uint64_t now,
                   bool lost = false, bool framed = true);
// Whether this pass needs a look at the game at all (a new request, a game being filmed or retried, or a slow
// re-check that is due): the caller skips the window search otherwise.
bool auto_wants_look(const AutoTarget& t, bool new_request, uint64_t now);
// The window auto_step asked for (FilmGame) could not be filmed: retried on the next passes like a missing one.
void auto_film_failed(AutoTarget& t);

}  // namespace javil
