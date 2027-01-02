#pragma once
// A game session's file: replay's fragments written one after the other while the game runs, each put right for its place
// in this file, so that the .part is a whole fragmented MP4 at any moment. At the end the index goes after them and 16
// bytes near the start change, which makes it an ordinary MP4. Win32 only, no Media Foundation.
#include <windows.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/session_files.h"
#include "core/session_index.h"

namespace javil::replay {

inline constexpr size_t kSessionQueueBytes = size_t(64) << 20;
inline constexpr int64_t kShortestSessionMs = 60'000;  // a shorter one is not kept

struct SessionFragment {
  std::vector<uint8_t> bytes;  // moof and mdat
  std::vector<TrackStart> starts;
  uint64_t stream_at = 0;  // where it was in replay's stream
  bool new_part = false;   // something before it was left out
};

// One session. Everything but open() and finish() returns at once, from any thread: a thread of its own writes. Destroyed
// without finish() it leaves its files as a crash would.
class SessionWriter {
 public:
  explicit SessionWriter(std::function<void()> before_write = {}) : before_write_(std::move(before_write)) {}  // for tests
  ~SessionWriter();
  SessionWriter(const SessionWriter&) = delete;
  SessionWriter& operator=(const SessionWriter&) = delete;

  // `final_path`: what the file is called once it is finished; its folder exists. `header`: replay's stream before its
  // first fragment.
  HRESULT open(const std::wstring& final_path, const std::vector<uint8_t>& header, const std::vector<std::wstring>& tracks);
  bool push(SessionFragment f);  // false, from then on: too much is waiting to be written, or a write failed
  void mark(int64_t stream_ms);  // one in a part that was left out is dropped
  void tracks(std::vector<std::wstring> names);
  HRESULT error() const;
  uint64_t bytes() const;  // of the file so far
  size_t queued() const;   // bytes that wait to be written

  struct Done {
    HRESULT hr = S_OK;
    std::wstring path;  // empty: too short and deleted, or `hr` is a failure and the .part stays for a repair
    int64_t ms = 0;
    uint64_t bytes = 0;
  };
  Done finish();  // once; writes what is waiting first

 private:
  struct Item {
    enum { Fragment, Mark, Tracks } what;
    SessionFragment fragment;
    int64_t ms = 0;
    std::vector<std::wstring> names;
  };
  void run();
  void end_thread();
  HRESULT write(Item& item);
  HRESULT note(const std::string& line);
  HRESULT note_marks();

  const std::function<void()> before_write_;
  std::wstring part_;
  HANDLE file_ = INVALID_HANDLE_VALUE, notes_file_ = INVALID_HANDLE_VALUE;
  SessionIndex index_;
  SessionNotes notes_;
  std::vector<int64_t> waiting_marks_;  // in replay's stream, not written that far yet
  std::thread thread_;

  mutable std::mutex mu_;
  std::condition_variable wake_;
  std::deque<Item> queue_;
  size_t queued_ = 0;  // bytes
  bool ending_ = false, refused_ = false;
  HRESULT error_ = S_OK;
  uint64_t at_ = 0;  // the end of the last whole fragment
};

enum class FinishStep { Index, Header, Names, Marks, Box, Rename, Notes };  // in this order; each can be the last before a crash

// Makes the ordinary MP4 of `file`, open for reading, writing and deleting and called `part`, which ends with its last
// fragment. It gets the name without .part, or the next free one: `path`. `go_on`: asked after each step, for tests; false
// stops there with E_ABORT. Any failure leaves something repair_session can go on with.
HRESULT finish_session(HANDLE file, const std::wstring& part, const SessionIndex& index, const SessionNotes& notes,
                       std::wstring& path, const std::function<bool(FinishStep)>& go_on = {});
// After a crash, at any point of the above or while it was written: finishes the file, or deletes it when it is too short.
// ERROR_SHARING_VIOLATION while somebody writes it. Nothing is changed unless it is an unfinished session in its place in
// `root`.
HRESULT repair_session(const std::wstring& part, const std::wstring& root, const std::function<bool(FinishStep)>& go_on = {});
// Repairs every unfinished session in these folders (see sessions_root), one after the other, in the background. One
// process at a time. The number of files that could not be repaired.
int finish_sessions(const std::vector<std::wstring>& roots);

}  // namespace javil::replay
