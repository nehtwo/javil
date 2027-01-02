#pragma once
// Whole game sessions while replay runs: takes every fragment of replay's stream, and writes the ones that are all game to
// that game's file (session_writer.h). Keeps the files within the space they may use. Never makes replay wait.
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/session_spans.h"
#include "replay/ring_stream.h"
#include "replay/session_writer.h"

namespace javil::replay {

enum class SessionEnd : uint32_t { Limit = 1, DriveFull = 2, Failed = 3 };

// All times are ms in replay's stream. Everything but finish() returns at once, but for stop(), which waits for what is
// already in memory to be sorted.
class SessionRecorder {
 public:
  enum class At { Finish, Finished, Look };  // a file is about to be finished; it is, but that is not noted; the space is looked at
  struct Setup {
    std::wstring root;                // the Javil Sessions folder; made when the first session starts
    std::function<uint64_t()> limit;  // bytes for all sessions; asked at every check
    uint64_t drive_floor = 0;         // free bytes on the drive below which a session ends
    uint32_t blocked_pid = 0;         // no session for this game until it has closed: one was stopped before
    int check_ms = 5000;              // how often the space is looked at
    // From a thread of the recorder's.
    std::function<void(bool)> on_recording;
    std::function<void(uint32_t pid, SessionEnd)> on_stopped;  // once a game at most
    std::function<void(At)> pause;                             // for tests
  };
  explicit SessionRecorder(Setup s);
  ~SessionRecorder();
  SessionRecorder(const SessionRecorder&) = delete;
  SessionRecorder& operator=(const SessionRecorder&) = delete;

  void fragment(const std::vector<uint8_t>& header, const RingFragment& f);  // RingStream's tap

  void game(uint32_t pid, const std::wstring& folder, int64_t at_ms);  // this game is filmed from here on
  void left(int64_t at_ms);                                            // something else is, or nothing
  void closed(uint32_t pid);                                           // the game's process ended, and so does its session
  void known_until(int64_t at_ms);  // nothing above will still be said about the time before
  void mark(int64_t at_ms);
  void tracks(std::vector<std::wstring> names);  // before the first game()

  void stop();    // replay stopped: nothing more is taken
  void finish();  // waits until every file is finished. Once the buffer is gone: it can take seconds

 private:
  struct Waiting {
    SessionFragment fragment;
    int64_t from, to;
  };
  struct Session {
    std::wstring path;  // once it is finished
    std::unique_ptr<SessionWriter> writer;
    uint32_t pid;
    int span;  // the last one written
  };
  struct Finishing {
    std::wstring path;
    std::shared_ptr<SessionWriter> writer;
    std::shared_ptr<std::atomic<bool>> done;
    std::thread thread;
  };
  void run();
  void watch_space();
  void sort(Waiting& w, const Verdict& v);
  void start(uint32_t pid, int span);
  void end_session(std::optional<SessionEnd> why);
  void check_space();
  void hand_over_marks();

  const Setup setup_;
  std::thread worker_, watcher_;

  // The worker's, and the watcher's under files_.
  std::mutex files_;
  std::optional<Session> now_;
  std::vector<Finishing> finishing_;
  std::set<uint32_t> no_session_;  // games that get none until their process has ended

  std::mutex mu_;  // held for moments only; taken after files_, never before
  std::condition_variable wake_;
  GameSpans spans_;
  std::vector<std::wstring> folders_;     // of each span
  std::map<uint32_t, int> closed_;        // a game's process: gone before this span
  std::deque<Waiting> waiting_;
  size_t waiting_bytes_ = 0;
  std::atomic<size_t> writer_bytes_{0};   // what the running session's file has not taken yet, lately
  bool lost_ = false;                     // too much was waiting: fragments are missing
  std::vector<int64_t> marks_;
  std::vector<std::wstring> tracks_;
  std::vector<uint8_t> header_;
  std::map<uint32_t, uint32_t> scales_;
  int64_t sorted_to_ = 0;
  bool stopping_ = false, stopped_ = false;
};

}  // namespace javil::replay
