#pragma once
// The tray's side of instant replay that needs no Win32 process calls: the seen-games list, the poll's edges, the
// rule rebuild throttle and the notification copy.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// Library folders are rebuilt at most once a minute while polls find no game.
inline constexpr uint64_t kRulesRebuildMs = 60000;
bool rules_rebuild_due(uint64_t now_ms, uint64_t built_ms);

// How long Quit waits for the children: 10 s, or with a replay save in flight 1.5 s per minute of the replay's
// length + 10 s (minutes clamped to 1-60), so a long save is not thrown away.
inline constexpr uint64_t kQuitWaitMs = 10000;
uint64_t quit_wait_ms(bool save_in_flight, int replay_minutes);

std::wstring replay_saved_title();  // REPLAY SAVED
std::wstring no_replay_title();     // NO REPLAY RUNNING
std::wstring no_replay_body(bool replay_on);
// A failed save: DiskFull -> NOT ENOUGH DISK SPACE, else REPLAY NOT SAVED.
std::wstring replay_failed_title(uint32_t warnings);
std::wstring replay_failed_body(uint32_t warnings);

}  // namespace javil
