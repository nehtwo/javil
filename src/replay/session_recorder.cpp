#include "replay/session_recorder.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "core/failure_log.h"
#include "core/fmp4.h"
#include "core/format.h"
#include "core/session_files.h"

namespace javil::replay {
namespace {

constexpr auto kTurn = std::chrono::milliseconds(250);  // how often what waits is looked at without a new fragment

bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

void log_hr(const wchar_t* what, HRESULT hr) {
  wchar_t line[128];
  swprintf_s(line, L"session: %s, hr=0x%08lX", what, static_cast<unsigned long>(hr));
  log_failure(line);
}

}  // namespace

SessionRecorder::SessionRecorder(Setup s) : setup_(std::move(s)) {
  if (setup_.blocked_pid) no_session_.insert(setup_.blocked_pid);
  worker_ = std::thread([this] { run(); });
  watcher_ = std::thread([this] { watch_space(); });
}

SessionRecorder::~SessionRecorder() {
  stop();
  finish();
}

// --- What replay says --------------------------------------------------------------------------------------------

void SessionRecorder::fragment(const std::vector<uint8_t>& header, const RingFragment& f) {
  {
    std::lock_guard lock(mu_);
    if (stopping_ || lost_) return;
    if (header_.empty()) {
      header_ = header;
      scales_ = fmp4::track_timescales(header.data(), header.size());
    }
    Waiting w{{}, INT64_MAX, 0};
    for (size_t i = 0; i < f.starts.size() && i < f.lengths.size(); ++i) {
      const auto scale = scales_.find(f.starts[i].track_id);
      if (f.lengths[i] == 0 || scale == scales_.end() || scale->second == 0) continue;
      w.from = std::min(w.from, int64_t(f.starts[i].start * 1000 / scale->second));
      w.to = std::max(w.to, int64_t(((f.starts[i].start + f.lengths[i]) * 1000 + scale->second - 1) / scale->second));
    }
    if (w.to == 0) return;
    if (waiting_bytes_ + writer_bytes_ + f.size > kSessionQueueBytes) {
      lost_ = true;
    } else {
      w.fragment = {{f.data, f.data + f.size}, f.starts, f.offset, false};
      waiting_bytes_ += f.size;
      waiting_.push_back(std::move(w));
    }
  }
  wake_.notify_all();
}

void SessionRecorder::game(uint32_t pid, const std::wstring& folder, int64_t at_ms) {
  std::lock_guard lock(mu_);
  spans_.open(pid, at_ms);
  folders_.push_back(folder);
}
void SessionRecorder::left(int64_t at_ms) {
  std::lock_guard lock(mu_);
  spans_.close(at_ms);
}
void SessionRecorder::closed(uint32_t pid) {
  std::lock_guard lock(mu_);
  closed_[pid] = int(folders_.size());
}
void SessionRecorder::known_until(int64_t at_ms) {
  {
    std::lock_guard lock(mu_);
    spans_.known_until(at_ms);
  }
  wake_.notify_all();
}
void SessionRecorder::mark(int64_t at_ms) {
  std::lock_guard lock(mu_);
  marks_.push_back(at_ms);
}
void SessionRecorder::tracks(std::vector<std::wstring> names) {
  std::lock_guard lock(mu_);
  tracks_ = std::move(names);
}

void SessionRecorder::stop() {
  {
    std::lock_guard lock(mu_);
    stopping_ = true;
    spans_.known_until(INT64_MAX / 2);
  }
  wake_.notify_all();
  if (worker_.joinable()) worker_.join();
  if (watcher_.joinable()) watcher_.join();
}

void SessionRecorder::finish() {
  for (Finishing& f : finishing_)
    if (f.thread.joinable()) f.thread.join();
  finishing_.clear();
}

// --- Sorting ------------------------------------------------------------------------------------------------------

void SessionRecorder::run() {
  for (;;) {
    std::optional<Waiting> w;
    Verdict v{Fate::Wait, 0, -1};
    bool lost = false, last = false;
    {
      std::unique_lock lock(mu_);
      const auto ready = [&] {
        if (!waiting_.empty()) v = spans_.judge(waiting_.front().from, waiting_.front().to);
        return v.fate != Fate::Wait;
      };
      wake_.wait_for(lock, kTurn, [&] { return ready() || stopping_ || lost_; });
      if (v.fate != Fate::Wait) {
        w = std::move(waiting_.front());
        waiting_.pop_front();
        waiting_bytes_ -= w->fragment.bytes.size();
        writer_bytes_ += w->fragment.bytes.size();
        sorted_to_ = std::max(sorted_to_, w->to);
      } else if (lost_) {  // what came before the gap can't be told yet, and nothing after it may follow it
        lost = true;
        waiting_.clear();
        waiting_bytes_ = 0;
        lost_ = false;
      } else {
        last = stopping_;
      }
    }
    std::lock_guard files(files_);
    if (w) sort(*w, v);
    if (lost && now_) end_session(SessionEnd::Failed);
    hand_over_marks();
    if (last) {
      end_session({});
      std::lock_guard lock(mu_);
      stopped_ = true;
      wake_.notify_all();
      return;
    }
    writer_bytes_ = now_ ? now_->writer->queued() : 0;
  }
}

void SessionRecorder::sort(Waiting& w, const Verdict& v) {
  const auto closed_before = [&](uint32_t pid) {  // the first stretch after its process ended; -1: it has not
    std::lock_guard lock(mu_);
    const auto c = closed_.find(pid);
    return c == closed_.end() ? -1 : c->second;
  };
  if (v.fate != Fate::Keep) {
    if (!now_) return;
    const int closed = closed_before(now_->pid);
    bool over = false;
    {
      std::lock_guard lock(mu_);
      over = spans_.over(now_->pid, now_->span, closed, w.from);
    }
    if (over) end_session({});  // what was the last of it is written
    return;
  }
  const int ended = closed_before(v.pid);
  const bool new_process = ended >= 0 && v.span >= ended;
  if (now_ && (now_->pid != v.pid || (new_process && now_->span < ended))) end_session({});
  if (!now_) {
    if (no_session_.contains(v.pid)) {
      if (!new_process) return;
      no_session_.erase(v.pid);
    }
    start(v.pid, v.span);
    if (!now_) return;
  }
  w.fragment.new_part = v.span != std::exchange(now_->span, v.span);
  if (!now_->writer->push(std::move(w.fragment))) {
    const HRESULT hr = now_->writer->error();
    const bool full = hr == HRESULT_FROM_WIN32(ERROR_DISK_FULL) || hr == HRESULT_FROM_WIN32(ERROR_HANDLE_DISK_FULL);
    log_hr(L"stopped, its file could not be written", hr);
    end_session(full ? SessionEnd::DriveFull : SessionEnd::Failed);
  }
}

void SessionRecorder::start(uint32_t pid, int span) {
  std::wstring folder;
  std::vector<std::wstring> tracks;
  {
    std::lock_guard lock(mu_);
    folder = join_path(setup_.root, folders_[size_t(span)]);
    tracks = tracks_;
  }
  Session s{{}, std::make_unique<SessionWriter>(), pid, span};
  HRESULT hr = ensure_dir(folder) ? S_OK : HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
  if (SUCCEEDED(hr)) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    s.path = unique_file(folder, session_name(t), [](const std::wstring& p) { return there(p) || there(p + L".part"); });
    hr = s.writer->open(s.path, header_, tracks);  // the header is set once, before any fragment got here
  }
  now_ = std::move(s);
  if (FAILED(hr)) {
    log_hr(L"its file could not be made", hr);
    now_->writer.reset();
    end_session(SessionEnd::Failed);
    return;
  }
  if (setup_.on_recording) setup_.on_recording(true);
}

void SessionRecorder::end_session(std::optional<SessionEnd> why) {
  if (!now_) return;
  hand_over_marks();
  Session s = std::move(*now_);
  now_.reset();
  std::erase_if(finishing_, [](Finishing& f) {
    if (!*f.done) return false;
    f.thread.join();
    return true;
  });
  if (s.writer) {
    std::shared_ptr<SessionWriter> writer = std::move(s.writer);
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread t([writer, done, pause = setup_.pause] {
      if (pause) pause(At::Finish);
      if (const auto d = writer->finish(); FAILED(d.hr)) log_hr(L"its file could not be finished", d.hr);
      if (pause) pause(At::Finished);
      *done = true;
    });
    finishing_.push_back({std::move(s.path), std::move(writer), std::move(done), std::move(t)});
    if (setup_.on_recording) setup_.on_recording(false);
  }
  if (!why) return;
  no_session_.insert(s.pid);
  if (setup_.on_stopped) setup_.on_stopped(s.pid, *why);
}

// Each mark to the session that runs as its time comes by; the writer knows whether it is in one of its parts.
void SessionRecorder::hand_over_marks() {
  std::vector<int64_t> due;
  {
    std::lock_guard lock(mu_);
    std::erase_if(marks_, [&](int64_t m) {
      if (m >= sorted_to_) return false;
      due.push_back(m);
      return true;
    });
  }
  if (now_ && now_->writer)
    for (const int64_t m : due) now_->writer->mark(m);
}

// --- Space --------------------------------------------------------------------------------------------------------

void SessionRecorder::watch_space() {
  for (;;) {
    {
      std::unique_lock lock(mu_);
      if (wake_.wait_for(lock, std::chrono::milliseconds(setup_.check_ms), [&] { return stopped_; })) return;
    }
    check_space();
  }
}

void SessionRecorder::check_space() {
  const SessionWriter* checked = nullptr;
  {
    std::lock_guard files(files_);
    if (now_) checked = now_->writer.get();
  }
  if (!checked) return;
  const auto end = [&](SessionEnd why) {
    std::lock_guard files(files_);
    if (now_ && now_->writer.get() == checked) end_session(why);
  };
  ULARGE_INTEGER free{};
  if (GetDiskFreeSpaceExW(setup_.root.c_str(), &free, nullptr, nullptr) && free.QuadPart < setup_.drive_floor)
    return end(SessionEnd::DriveFull);
  // Looking through the folders takes its time, so nothing waits for it.
  if (setup_.pause) setup_.pause(At::Look);
  std::vector<SessionFile> sessions = find_sessions(setup_.root);
  // Only then what is running, and one that is being finished counts as that, even if it was among them already.
  uint64_t bytes = 0;
  bool others = false;
  {
    std::lock_guard files(files_);
    if (!now_ || now_->writer.get() != checked) return;  // the next look is at the one that runs now
    bytes = now_->writer->bytes();
    for (const Finishing& f : finishing_) {
      if (*f.done) continue;
      bytes += f.writer->bytes();
      others = true;
      std::erase_if(sessions, [&](const SessionFile& s) { return _wcsicmp(s.path.c_str(), f.path.c_str()) == 0; });
    }
  }
  std::vector<std::wstring> failed;  // open in another program: the next oldest goes, and this one is tried again next time
  const auto kept = [&](const std::wstring& path) {
    return session_held(path) || std::find(failed.begin(), failed.end(), path) != failed.end();
  };
  for (;;) {
    const SpaceStep step = space_step(sessions, bytes, setup_.limit(), kept);
    if (step.what == SpaceStep::Fine) return;
    if (step.what == SpaceStep::End) {
      // One still being finished will be there to delete at the next look.
      if (!others) end(SessionEnd::Limit);
      return;
    }
    const std::wstring path = sessions[step.which].path;
    if (delete_session(path, setup_.root)) sessions.erase(sessions.begin() + ptrdiff_t(step.which));
    else failed.push_back(path);
  }
}

}  // namespace javil::replay
