#pragma once
// The tray's side of instant replay that needs no Win32 process calls: the seen-games list, the poll's edges, the
// rule rebuild throttle and the notification copy.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/settings.h"

namespace javil {

// replay_seen.txt is UTF-8, one path per line, CRLF; a UTF-16LE file with a BOM also reads.
std::wstring decode_seen_text(std::string_view bytes);
std::string seen_line(std::wstring_view exe_path);  // UTF-8 path + "\r\n"

// The games already in replay_seen.txt, compared like classify_game does (case and slashes ignored).
class SeenGames {
 public:
  SeenGames() = default;
  explicit SeenGames(std::wstring_view file_text);
  // True when `exe_path` was not listed yet (it is listed from now on).
  bool add(std::wstring_view exe_path);
  size_t size() const { return keys_.size(); }

 private:
  std::vector<std::wstring> keys_;
};

// Reads the whole file (a missing file is an empty list).
SeenGames load_seen(const std::wstring& file);
// Appends one line, creating the file and its own folder if needed. False on any write failure.
bool append_seen(const std::wstring& file, std::wstring_view exe_path);
// %APPDATA%\javil\replay_seen.txt, beside settings.ini.
std::wstring replay_seen_path();

// What one 3 s poll means for the controller. `tracked_pid` is the game whose exit the tray waits on (0: none);
// `front_pid` the recognised game in front (0: none). Another game in front while one is tracked counts as the
// tracked one leaving the front.
enum class PollStep { None, Front, LeftFront };
struct FrontEdge {
  bool game_in_front = false;  // the last poll fed Front
  PollStep step(uint32_t tracked_pid, uint32_t front_pid);
};

// After a settings reload: the tracked game no longer counts. Decided from the lists only (never a new folder scan):
// it is now excluded, or it was a game only by being added and is no longer added. `in_library`: the exe lay under a
// library folder (and was no redistributable) when it was tracked. Added wins over excluded, as in classify_game.
bool tracked_game_dropped(const std::vector<std::wstring>& added, const std::vector<std::wstring>& excluded,
                          std::wstring_view exe, bool in_library);

// The replay process reads these at its start (length, mic, fps, bitrate, resolution cap, mic device, save folder,
// SEPARATE TRACKS, and the replay webcam on/off and, while on, its camera settings): a reload restarts it only when one of them
// changed. The replay-saved sound volume is not one: the process reads it again when the sound plays.
bool replay_settings_differ(const Settings& a, const Settings& b);

// What a settings reload tells the replay controller. `old_s` is what the tray held before the reload, `spawn_s` what
// the last replay child read at its start. The mode (GAMES / DESKTOP) always reaches the controller when it changed,
// even if the child was started in the mode now chosen again (a game child that never restarted in between).
enum class ReplayReload { None, SettingChanged, SettingsReloaded };
ReplayReload replay_reload(const Settings& old_s, const Settings& new_s, const Settings& spawn_s);

// A replay save's temporary file, left when the process was killed mid-save:
// "javil_YYYY-MM-DD_HH-MM-SS replay.mp4.part" or "... replay_<n>.mp4.part" (any case). Nothing else matches.
bool is_replay_part_name(std::wstring_view name);
// Deletes the matching files, and what a killed --export left (is_edit_part_name), in `dir` and in the folders directly below it (each game has one), never through a link.
void delete_replay_parts(const std::wstring& dir);

// Library folders are rebuilt at most once a minute while polls find no game.
inline constexpr uint64_t kRulesRebuildMs = 60000;
bool rules_rebuild_due(uint64_t now_ms, uint64_t built_ms);

// How long Quit waits for the children: 10 s, or with a replay save in flight 1.5 s per minute of the replay's
// length + 10 s (minutes clamped to 1-60), so a long save is not thrown away.
inline constexpr uint64_t kQuitWaitMs = 10000;
uint64_t quit_wait_ms(bool save_in_flight, int replay_minutes);

// How long one replay save may run before it is given up on (and, with a stop pending, the child is killed):
// the larger of 6 s per minute of replay + 30 s and 3x the estimated clip size at 40 MB/s (a slow drive), at most
// 15 minutes. Minutes are clamped to 1-60.
inline constexpr uint64_t kSaveLimitMaxMs = 15ull * 60 * 1000;
uint64_t replay_save_limit_ms(int replay_minutes, uint64_t estimate_bytes);

std::wstring replay_saved_title();  // REPLAY SAVED
std::wstring no_replay_title();     // NO REPLAY RUNNING
// `desktop` (DESKTOP and AUTO, whose child runs without a game) has no "no game" case: the replay is paused (`paused`: a
// recording or GIF is running), blocked (`nogpu`: no hardware encoder, which a settings change cannot fix; else another
// block) or still starting.
std::wstring no_replay_body(bool replay_on, bool nothing_buffered = false, bool desktop = false, bool blocked = false,
                           bool paused = false, bool nogpu = false);
// A failed save: DiskFull -> NOT ENOUGH DISK SPACE, else REPLAY NOT SAVED.
std::wstring replay_failed_title(uint32_t warnings);
std::wstring replay_failed_body(uint32_t warnings);
// A whole session that ended before its game (SessionStoppedMsg's reason).
std::wstring session_stopped_title();
std::wstring session_stopped_body(uint32_t reason);

}  // namespace javil
