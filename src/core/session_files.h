#pragma once
// A whole game session kept as one file: where it is and what it is called, the notes beside it while it is recorded, how
// much space all of them may use, and which files may be deleted for that. Win32 file calls, no Media Foundation.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/session_index.h"  // TrackStart

namespace javil {

std::wstring sessions_root(const std::wstring& save_dir);  // Javil Sessions, in the save folder; a folder a game in it
std::wstring session_name(const SYSTEMTIME& start);        // "javil_<date>_<time> session.mp4"
// The time in such a name. Nothing unless it is exactly that, or that with _2, _3 and so on before its ending.
std::optional<SYSTEMTIME> session_start(std::wstring_view file_name);
// What a clip from `from_ms` of a session is saved as: in the game's folder of the save folder, by its own time, then 2, 3
// and so on. Empty when `session` is not where and called what a session is.
std::wstring session_clip_name(const std::wstring& session, int64_t from_ms, const std::function<bool(const std::wstring&)>& exists);
bool is_session_part(std::wstring_view file_name);  // the same with .part after it: still being recorded, or cut short
bool has_session_part(const std::wstring& root);     // one is in a game's folder there

// What makes a finished file a session, and not a clip that was named like one.
std::vector<uint8_t> session_box(int64_t ms, int parts);

// What a session's own file cannot hold until it is finished, kept in a text beside it that is only ever added to.
struct SessionNotes {
  struct Part {
    uint64_t at;  // where its first fragment is in the session's file
    std::vector<TrackStart> starts;
    bool operator==(const Part&) const = default;
  };
  std::vector<std::wstring> tracks;
  std::vector<int64_t> marks;  // ms in the session
  std::vector<Part> parts;
  bool flags_wrong = false;  // SessionIndex::flags_wrong: after a crash the pictures have to be read
};
std::string tracks_note(const std::vector<std::wstring>& tracks);  // one line of UTF-8 each
std::string mark_note(int64_t ms);
std::string part_note(const SessionNotes::Part& part);
std::string flags_note();
// The last line of tracks counts. A line without its end, or that says nothing, is left out.
SessionNotes parse_notes(std::string_view text);

// An open file (read access, FILE_FLAG_OPEN_REPARSE_POINT) is where a session belongs, root\<game>\<its name>, and no link.
// `part`: one still without its index. Nothing may be changed or deleted in `root` that is not this.
bool is_session_place(HANDLE file, const std::wstring& root, bool part);

struct SessionFile {
  std::wstring path, game;
  uint64_t bytes = 0;
  SYSTEMTIME start{};
};
std::vector<SessionFile> find_sessions(const std::wstring& root);  // the finished ones, which delete_session would take
uint64_t sessions_bytes(const std::wstring& root);   // of those, and of the ones not finished yet
std::wstring session_hours_text(uint64_t limit, uint64_t bytes_per_hour);  // ABOUT 7 HOURS, UNDER 1 HOUR
std::wstring session_used_text(uint64_t bytes);                            // 31 GB USED
std::wstring session_space_text(uint64_t bytes, int limit_gb);             // 31 OF 50 GB
struct SpaceStep {
  enum What { Fine, Delete, End } what;
  size_t which;  // to delete
  bool operator==(const SpaceStep&) const = default;
};
// What to do so that the sessions and the running one's `running` bytes stay within `limit`: nothing, delete the oldest
// (by the time in its name) that is not `held`, or end the running one.
SpaceStep space_step(const std::vector<SessionFile>& sessions, uint64_t running, uint64_t limit,
                     const std::function<bool(const std::wstring&)>& held);
// For good, not to the Recycle Bin. False, with the file still there, unless it is a finished session in its place.
bool delete_session(const std::wstring& path, const std::wstring& root);
uint64_t session_drive_floor(uint64_t replay_estimate);  // free space below which a session ends: 5 GB, or what a replay needs to start
inline constexpr int kSessionsMinGb = 10, kSessionsMaxGb = 500, kSessionsStepGb = 10;
int clamp_sessions_gb(int gb);                           // to the nearest of them

// While one of these is there, in any process, the session is open in the clips window or is being saved from.
class SessionHold {
 public:
  explicit SessionHold(const std::wstring& path);
  ~SessionHold();
  SessionHold(const SessionHold&) = delete;
  SessionHold& operator=(const SessionHold&) = delete;

 private:
  HANDLE h_;
};
bool session_held(const std::wstring& path);

}  // namespace javil
