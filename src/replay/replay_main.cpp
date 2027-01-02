// The instant replay process (javil.exe --replay <pid>, or --replay-test for checks): the game's window ->
// VideoSession (fragmented MP4, GPU encoder) -> RingStream pieces in the buffer folder. A save runs on a worker thread
// (snapshot -> join -> clip) while encoding carries on. One STA thread owns the message window, pumps the capture
// items' Closed events and runs the loop below; it re-acquires the game's window when it closes.
#include "replay/replay_main.h"

#include <windows.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <objbase.h>

#include <cwchar>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "core/failure_log.h"
#include "core/format.h"
#include "core/ipc.h"
#include "core/picker_logic.h"
#include "core/replay_buffer.h"
#include "core/replay_logic.h"
#include "core/resolution.h"
#include "core/selection.h"
#include "core/session_files.h"
#include "core/session_logic.h"
#include "core/session_spans.h"
#include "core/settings.h"
#include "media/camera.h"
#include "recorder/recorder_main.h"  // media_foundation_present
#include "recorder/video_session.h"
#include "recorder/window_rect.h"
#include "replay/joiner.h"
#include "replay/ring_stream.h"
#include "replay/session_recorder.h"
#include "tray/game_watch.h"
#include "ui/sound_player.h"

namespace javil {

namespace {

using Microsoft::WRL::ComPtr;
using replay::RingStream;

constexpr double kPieceSeconds = 10.0;
constexpr double kSlackSeconds = 10.0;        // one piece beyond LENGTH, so a save always covers it
constexpr int kCutExtraSeconds = 5;           // the cut asks for this much more than LENGTH (keyframe slack)
constexpr ULONGLONG kFirstFrameMs = 5000;     // no frame by then: the game cannot be captured
constexpr ULONGLONG kWindowSearchMs = 10000;  // a closed window: look this long for the process's next one
constexpr DWORD kPollMs = 250;
constexpr ULONGLONG kPrimaryCheckMs = 2000;  // desktop: how often to check the main monitor is still the one recorded
constexpr DWORD kOtherReplayMs = 5000;  // how long to wait for another replay process to let go of the buffer
constexpr UINT kSendTimeoutMs = 2000;

bool file_exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring folder_of(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

// --- The game's window -------------------------------------------------------------------------------------------

RECT frame_bounds(HWND h) {
  RECT r{};
  if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
  return r;
}

struct Largest {
  DWORD pid;
  HWND best;
  int64_t area;
};

BOOL CALLBACK consider_window(HWND h, LPARAM lp) {
  Largest& l = *reinterpret_cast<Largest*>(lp);
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  if (pid != l.pid || !IsWindowVisible(h) || IsIconic(h)) return TRUE;
  if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
  DWORD cloaked = 0;
  if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
  const RECT r = frame_bounds(h);
  const int64_t w = r.right - r.left, ht = r.bottom - r.top;
  if (w >= 2 && ht >= 2 && w * ht > l.area) {
    l.best = h;
    l.area = w * ht;
  }
  return TRUE;
}

// The process's largest visible top-level window (not minimised, cloaked or a tool window); nullptr if none.
HWND largest_window(uint32_t pid) {
  Largest l{pid, nullptr, 0};
  EnumWindows(consider_window, reinterpret_cast<LPARAM>(&l));
  return l.best;
}

// AUTO: the game the tray named, opened once per request (SYNCHRONIZE only, nothing more) and held until the next
// request or the end, so its exit wakes the loop and its pid cannot be reused by another process meanwhile.
class HeldGame {
 public:
  HeldGame() = default;
  ~HeldGame() { close(); }
  HeldGame(const HeldGame&) = delete;
  HeldGame& operator=(const HeldGame&) = delete;

  // A new request: the same running game keeps its handle; anything else lets go of the old one first. A pid that
  // cannot be opened (it exited already) counts as not running until the next request.
  void request(uint32_t pid) {
    if (pid != 0 && pid == pid_ && h_) return;
    close();
    pid_ = pid;
    if (pid) h_ = OpenProcess(SYNCHRONIZE, FALSE, pid);
  }
  // The game exited (its handle was signalled): let go, so the loop no longer wakes on it.
  void exited() { close(); }
  uint32_t pid() const { return pid_; }
  HANDLE handle() const { return h_; }  // in the loop's wait list while not null
  bool alive() const { return h_ != nullptr; }

 private:
  void close() {
    if (h_) CloseHandle(h_);
    h_ = nullptr;
  }
  uint32_t pid_ = 0;
  HANDLE h_ = nullptr;
};

// --- The tray ----------------------------------------------------------------------------------------------------

// The tray's message window. Absent in --replay-test. A send that fails (the tray is busy or hung) is only lost;
// the replay stops once the window itself is gone (IsWindow), never on a failed send.
struct TrayLink {
  HWND tray = nullptr;
  HWND self = nullptr;

  bool send(ULONG_PTR kind, const void* data, DWORD size) {
    if (!tray || !self) return false;
    COPYDATASTRUCT cd{kind, size, const_cast<void*>(data)};
    DWORD_PTR reply = 0;
    return SendMessageTimeoutW(tray, WM_COPYDATA, reinterpret_cast<WPARAM>(self), reinterpret_cast<LPARAM>(&cd),
                               SMTO_ABORTIFHUNG, kSendTimeoutMs, &reply) &&
           reply != 0;
  }
  bool tray_gone() const { return tray && !IsWindow(tray); }
  void state(uint32_t s) {
    const ReplayStateMsg m{s};
    send(kCopyReplayState, &m, sizeof m);
  }
};

// What the message window was asked; the loop reads and clears them.
struct Requests {
  bool stop = false;
  bool save = false;
  std::vector<int64_t> moments;    // MARK A MOMENT, by QueryPerformanceCounter
  std::optional<uint32_t> target;  // AUTO: the latest game the tray named (0: none), not yet acted on
};
Requests g_requests;

LRESULT CALLBACK replay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_JAVIL_STOP) {
    g_requests.stop = true;
    return 0;
  }
  if (msg == WM_JAVIL_SAVE_REPLAY) {
    g_requests.save = true;
    return 0;
  }
  if (msg == WM_JAVIL_MARK) {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    g_requests.moments.push_back(now.QuadPart);
    return 0;
  }
  if (msg == WM_JAVIL_REPLAY_TARGET) {  // only the newest counts; read by an AUTO replay alone
    g_requests.target = uint32_t(wp);
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND create_ipc_window() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = replay_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kReplayClass;
  if (!RegisterClassExW(&wc)) return nullptr;
  return CreateWindowExW(0, kReplayClass, L"javil", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
}

// --- Saving ------------------------------------------------------------------------------------------------------

struct SaveJob {
  RingStream* ring = nullptr;
  std::wstring buffer_dir;
  std::wstring out;       // empty: a new replay clip name in the Settings save folder
  std::wstring save_dir;  // Settings' save folder (empty: the default one)
  int minutes = 0;
  EncodeChoice choice{{0, 0}, 0};
  // The replay-saved sound as the save starts: the volume read from this ini when it plays (so a change in Settings needs
  // no restart), `sound_volume` when the key is missing. An empty ini: no sound (test mode).
  std::wstring sound_ini;
  int sound_volume = 0;
  std::vector<std::wstring> track_names;  // of the clip's sound tracks, in file order
  std::vector<int64_t> moments;  // ms in the stream
  std::wstring game;  // the game the clip is of, for its folder; empty: none
};

struct SaveOutcome {
  RecordResultMsg msg{};
  HRESULT hr = E_FAIL;
};

// The last `minutes` into a playable MP4: a cut of a few seconds more, and the clip starts at the keyframe that keeps
// it at least `minutes` long (whatever the encoder's keyframe spacing).
SaveOutcome save_clip(const SaveJob& job) {
  SaveOutcome o;
  uint32_t warnings = 0;
  std::wstring path = job.out, clips;
  bool new_folder = false;  // `clips` is the game's folder, and was made for this clip
  if (path.empty()) {
    const SaveDirChoice dir = choose_save_dir(job.save_dir, default_save_dir(), ensure_dir);
    if (!dir.usable) {
      o.msg = failed_result(SaveFailed, L"");
      o.hr = HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
      return o;
    }
    if (dir.fell_back) warnings |= SaveDirFallback;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    clips = clip_dir(dir.dir, game_folder_name(job.game), ensure_dir, &new_folder);
    path = unique_replay_clip_path(clips, now, file_exists);
  } else if (!ensure_dir(folder_of(path))) {
    o.msg = failed_result(SaveFailed, L"");
    o.hr = HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
    return o;
  }
  const replay::Snapshot snap = job.ring->begin_save();
  const uint64_t vts = snap.ring.video_timescale();
  const uint64_t target = uint64_t(job.minutes) * 60 * vts;
  const uint64_t want = target + uint64_t(kCutExtraSeconds) * vts;
  const replay::JoinResult r = replay::join(snap, want, target, job.buffer_dir, path, job.track_names, job.moments);
  job.ring->end_save();
  o.hr = r.hr;
  if (SUCCEEDED(r.hr))
    o.msg = saved_result(path, warnings, r.duration_ms, r.bytes, job.choice);
  else if (r.hr == HRESULT_FROM_WIN32(ERROR_DISK_FULL))
    o.msg = failed_result(warnings | DiskFull, L"");
  else if (r.hr == HRESULT_FROM_WIN32(ERROR_NO_DATA))
    o.msg = failed_result(warnings | NothingBuffered, L"");
  else
    o.msg = failed_result(warnings | WriteFailed, L"");
  if (FAILED(r.hr) && new_folder) RemoveDirectoryW(clips.c_str());  // only when it is empty
  return o;
}

// One save at a time on its own thread; done() is signalled when its outcome is ready, and the thread ends right after.
// The sound plays the moment a save starts (start() starts it, on a thread of its own), not when the clip is written:
// the save keeps only what was buffered before it began, so the sound is never in that clip. The destructor waits for
// every sound, so the process never exits mid-sound.
class Saver {
 public:
  Saver() = default;
  ~Saver() {
    wait();
    for (std::thread& t : sounds_) t.join();
    if (done_) CloseHandle(done_);
  }
  Saver(const Saver&) = delete;
  Saver& operator=(const Saver&) = delete;

  bool busy() const { return busy_; }
  HANDLE done() const { return done_; }
  // Not while busy(): the previous save has been taken, so its thread has finished or is just returning.
  void start(SaveJob job) {
    wait();
    ResetEvent(done_);
    busy_ = true;
    // Not once a stop has been asked: the tray stops the replay to start a recording, whose capture the jingle could
    // otherwise get into.
    if (!job.sound_ini.empty() && !g_requests.stop) {
      const int v = read_sound_volume(job.sound_ini, kSoundSliderReplaySaved, job.sound_volume);
      if (v > 0) sounds_.emplace_back([v] { play_sound_sync(Sound::ReplaySaved, v); });
    }
    thread_ = std::thread([this, job = std::move(job)] {
      const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      outcome_ = save_clip(job);
      if (SUCCEEDED(co)) CoUninitialize();
      SetEvent(done_);  // outcome_ is not touched again
    });
  }
  // After done() is signalled (or wait()): the outcome.
  SaveOutcome take() {
    wait();
    busy_ = false;
    ResetEvent(done_);
    return outcome_;
  }
  // Waits for a running save to finish.
  void wait() {
    if (thread_.joinable()) thread_.join();
  }

 private:
  HANDLE done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::thread thread_;
  std::vector<std::thread> sounds_;  // joined by the destructor
  bool busy_ = false;    // the loop's thread only
  SaveOutcome outcome_;  // written by the worker before done_ is set
};

// The tick that says a moment was marked, as loud as the replay-saved sound. Like that one it is never in a clip: games are
// recorded by their own sound, and all else without javil's.
class Tick {
 public:
  Tick() = default;
  ~Tick() { wait(); }
  Tick(const Tick&) = delete;
  Tick& operator=(const Tick&) = delete;
  void play(const std::wstring& ini, int fallback) {
    wait();  // the last one, a few hundredths of a second
    const int v = read_sound_volume(ini, kSoundSliderReplaySaved, fallback);
    if (v > 0) thread_ = std::thread([v] { play_sound_sync(Sound::Moment, v); });
  }

 private:
  void wait() {
    if (thread_.joinable()) thread_.join();
  }
  std::thread thread_;
};

// --- The run -----------------------------------------------------------------------------------------------------

struct RunArgs {
  uint32_t pid = 0;         // GAMES: the game; 0 in DESKTOP and AUTO
  ReplayMode mode = ReplayMode::Games;  // DESKTOP: the main monitor (or `monitor`), no game; AUTO: both by turns
  std::optional<size_t> monitor;  // test, desktop: this monitor instead of the main one
  // Test, AUTO: the requests the tray would send, on a schedule (seconds from the start; < 0: never).
  uint32_t test_game = 0;
  double game_at = -1;
  double desktop_at = -1;
  int minutes = 0;          // 0: Settings' replay_minutes
  std::wstring buffer;      // the buffer folder
  std::wstring out;         // test: the clip's path; empty: the save folder
  std::wstring settings;    // test: the settings file to read; empty: settings.ini
  double save_after = -1;   // test: save after this many seconds, then stop (< 0: only on WM_JAVIL_SAVE_REPLAY)
  TrayLink* link = nullptr;  // null in test mode
  std::wstring sessions_root;  // test: record whole sessions in here; empty: as Settings says, never in a test
  uint32_t no_session_pid = 0;  // a game whose session was stopped before: none until it has closed
  uint32_t tray_pid = 0;     // the tray's process: with system sound, its sounds (and its children's) are left out
};

struct RunResult {
  uint32_t state = 0;  // a kReplay* failure, 0 when the replay ran until it was stopped or the game exited
  HRESULT hr = S_OK;
  bool saved = false;  // test: a save finished (`save` holds it)
  SaveOutcome save;
  std::unique_ptr<replay::SessionRecorder> sessions;  // stopped; its finish() is still to come
};

// What the recorder's threads have to tell the tray, sent by the loop: a send can wait for a busy tray.
class SessionNews {
 public:
  void recording(bool on) {
    std::lock_guard lock(mu_);
    on_ = on;
  }
  void stopped(SessionStoppedMsg m) {
    std::lock_guard lock(mu_);
    stopped_.push_back(m);
  }
  void send(TrayLink& link) {
    std::vector<SessionStoppedMsg> stopped;
    bool on = false;
    {
      std::lock_guard lock(mu_);
      stopped.swap(stopped_);
      on = on_;
    }
    if (on != std::exchange(told_, on)) link.state(on ? kReplaySessionOn : kReplaySessionOff);
    for (const SessionStoppedMsg& m : stopped) link.send(kCopySessionStopped, &m, sizeof m);
  }

 private:
  std::mutex mu_;
  bool on_ = false, told_ = false;  // told_: the loop's
  std::vector<SessionStoppedMsg> stopped_;
};

// Names games by the library folders, which are read at the start and again (at most once a minute, as the tray does)
// when a lookup finds no game: one may have been installed since. The games added and excluded in Settings are read
// again from `ini` at every lookup, since a change there does not restart the replay.
class GameNames {
 public:
  GameNames(const Settings& s, std::wstring ini) : settings_(s), ini_(std::move(ini)) { rebuild(); }
  template <class Lookup>
  std::wstring find(const Lookup& lookup) {
    if (refresh_game_lists(ini_, settings_)) rebuild();
    std::wstring name = lookup(rules_);
    if (name.empty() && GetTickCount64() - built_ >= kRebuildMs) {
      rebuild();
      name = lookup(rules_);
    }
    return name;
  }
  std::wstring of_process(uint32_t pid) {
    return find([&](const GameRules& r) { return game_of_process(r, pid); });
  }
  std::wstring at_point(PointI p) {
    return find([&](const GameRules& r) { return game_at_point(r, p); });
  }

 private:
  static constexpr ULONGLONG kRebuildMs = 60'000;
  void rebuild() {
    rules_ = build_game_rules(settings_);
    built_ = GetTickCount64();
  }
  Settings settings_;
  std::wstring ini_;
  GameRules rules_;
  ULONGLONG built_ = 0;
};

uint32_t start_failure_state(HRESULT hr, uint32_t warnings) {
  if (hr == MF_E_TOPO_CODEC_NOT_FOUND) return kReplayNoGpu;
  if (warnings & (WindowClosed | GpuFailed)) return kReplayCantCapture;
  return kReplayFailed;
}

// Whole sessions, when they are asked for and there can be a game. Its news go to `news`, which outlives it.
std::unique_ptr<replay::SessionRecorder> make_sessions(const RunArgs& a, const Settings& settings, const std::wstring& ini,
                                                       uint64_t estimate, const std::shared_ptr<SessionNews>& news) {
  if (a.mode == ReplayMode::Desktop || (a.link ? !settings.sessions : a.sessions_root.empty())) return nullptr;
  replay::SessionRecorder::Setup s;
  s.root = a.sessions_root;
  if (s.root.empty()) {
    const SaveDirChoice dir = choose_save_dir(settings.save_dir, default_save_dir(), ensure_dir);
    if (!dir.usable) {
      log_failure(L"session: no folder to record in");
      return nullptr;
    }
    s.root = sessions_root(dir.dir);
  }
  s.limit = [ini, fallback = settings.sessions_gb] { return uint64_t(read_sessions_gb(ini, fallback)) * 1'000'000'000; };
  s.drive_floor = session_drive_floor(estimate);
  s.blocked_pid = a.no_session_pid;
  s.on_recording = [news](bool on) { news->recording(on); };
  s.on_stopped = [news](uint32_t pid, replay::SessionEnd why) { news->stopped({uint32_t(why), pid}); };
  return std::make_unique<replay::SessionRecorder>(std::move(s));
}

// Its folder in Javil Sessions: as its clips' folder, or its program's name when it is not known as a game.
std::wstring session_folder(const std::wstring& game, uint32_t pid) {
  std::wstring folder = game_folder_name(game);
  if (!folder.empty()) return folder;
  const std::wstring exe = exe_path_of(pid);
  const std::wstring name = exe.substr(exe.find_last_of(L'\\') + 1);
  folder = game_folder_name(name.substr(0, name.find_last_of(L'.')));
  return folder.empty() ? L"Other" : folder;
}

// Capture, encode and keep the ring until a stop; the buffer folder exists and is empty. Saves on request. Returns
// with the session stopped, the save joined and reported, the writer abandoned and the ring's files deleted.
void keep_replay(const RunArgs& a, const Settings& settings, HANDLE game, const CaptureTarget& target, int minutes,
                 uint64_t estimate, uint64_t monitor_id, RunResult& res) {
  ComPtr<RingStream> ring;
  res.hr = replay::create_ring_stream(a.buffer, double(minutes) * 60.0 + kSlackSeconds, kPieceSeconds, 2 * estimate,
                                      ring);
  if (FAILED(res.hr)) {
    res.state = kReplayFailed;
    return;
  }
  const auto times = std::make_shared<PictureTimes>();
  ring->set_picture_times(times);
  const std::wstring ini = a.settings.empty() ? settings_path() : a.settings;
  const auto news = std::make_shared<SessionNews>();
  res.sessions = make_sessions(a, settings, ini, estimate, news);
  replay::SessionRecorder* const sessions = res.sessions.get();
  if (sessions)
    ring->set_tap([sessions](const std::vector<uint8_t>& header, const replay::RingFragment& f) { sessions->fragment(header, f); });
  Saver saver;
  Tick tick;
  {
    // The webcam, when asked for and started by the tray (never in a test run, which reads the user's real settings).
    // Declared before the session so it outlives it. The session opens it once the replay has started, and closes and
    // retries it when it fails, the replay going on without it meanwhile. It is released (light off) as soon as the
    // session has stopped, before the tray hears the replay let go: a recording that follows can then open it.
    Camera camera;
    const bool want_camera = settings.replay_camera && a.link;
    VideoSession session;
    session.watch_game_lists(ini);
    const ULONGLONG started = GetTickCount64();  // the 5 s for a first frame count from here
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    res.hr = session.start_replay(target, settings, ring.Get(), qpc.QuadPart, a.buffer,
                                  want_camera ? &camera : nullptr, a.mode, a.tray_pid, times);
    if (FAILED(res.hr)) {
      res.state = start_failure_state(res.hr, session.warnings());
      session.abandon();
      res.sessions.reset();
      ring->delete_all();
      return;
    }
    if (a.link) a.link->state(kReplayRunning);
    const bool screen = replay_films_screen(a.mode), autom = a.mode == ReplayMode::Auto;
    // AUTO: which phase the tray was last told (the desktop first, right after Running), and the switching rule.
    uint32_t reported = 0;
    const auto report_phase = [&](uint32_t phase) {
      if (!autom || phase == reported) return;
      reported = phase;
      if (a.link) a.link->state(phase);
    };
    report_phase(kReplayAutoDesktop);
    AutoTarget aim;
    HeldGame held;             // AUTO: the requested game's process
    bool on_game = false;      // AUTO: a game's window is being filmed
    bool game_lost = false;    // AUTO: the filmed game's window closed; back to the desktop on this pass
    std::optional<uint32_t> pending;  // AUTO: the newest request, held until the desktop has framed
    bool game_sent = false, desktop_sent = false;  // test schedule

    const auto report = [&](const SaveOutcome& o) {
      if (a.link) {
        a.link->send(kCopyReplaySaved, &o.msg, sizeof o.msg);
      } else {
        res.saved = true;
        res.save = o;
      }
    };
    const bool sound = a.link != nullptr;  // never in test mode
    const SaveJob job_base{ring.Get(), a.buffer, a.out, settings.save_dir, minutes, session.choice(),
                           sound ? settings_path() : std::wstring(), sound ? settings.sound_replay_saved : 0};

    bool framed = false, save_asked = false;
    ULONGLONG last_primary_check = GetTickCount64();
    uint64_t recorded_monitor = monitor_id;  // desktop: the monitor being recorded
    // Which game a save is of, for its folder.
    GameNames names(settings, ini);
    ReplayGame seen;
    if (a.mode == ReplayMode::Games) seen.tracked = names.of_process(a.pid);
    // The game whose session runs, or could: its process, held so that its end is seen whatever is filmed by then.
    HeldGame session_game;
    bool session_open = false;  // it is what is filmed
    const auto session_enter = [&](uint32_t pid, const std::wstring& game, int64_t at) {
      if (!sessions) return;
      session_game.request(pid);
      sessions->game(pid, session_folder(game, pid), at);
      session_open = true;
    };
    const auto session_leave = [&] {  // before anything else can be in a picture
      if (std::exchange(session_open, false)) sessions->left(session.stream_ms() - kSpanMarginMs);
    };
    if (sessions) {
      sessions->tracks(session.track_names());
      if (a.mode == ReplayMode::Games) session_enter(a.pid, seen.tracked, 0);
    }
    uint32_t seen_pid = 0;      // AUTO: the game `seen` names while it is filmed
    ULONGLONG seen_until = 0;   // AUTO: when it was last filmed
    const auto start_save = [&] {
      if (a.mode == ReplayMode::Desktop && a.out.empty()) {
        RectI screen_rect = target.rect;
        for (const MonitorInfo& m : enumerate_monitors(false))
          if (m.id == recorded_monitor) screen_rect = m.bounds;
        seen.on_screen = names.at_point({screen_rect.l + screen_rect.w() / 2, screen_rect.t + screen_rect.h() / 2});
      }
      seen.ended_ms_ago = GetTickCount64() - seen_until;
      SaveJob job = job_base;
      job.track_names = session.track_names();
      job.moments = session.moments();
      job.game = replay_clip_game(a.mode, seen, uint64_t(minutes) * 60'000);
      saver.start(std::move(job));
    };
    ULONGLONG lost_deadline = 0, last_search = 0;  // lost_deadline != 0: looking for the game's next window
    for (;;) {
      if (g_requests.stop) break;
      if (!g_requests.moments.empty()) {  // before a save asked for just after
        const size_t before = session.moments().size();
        for (int64_t at : std::exchange(g_requests.moments, {})) session.add_moment(at);
        if (sessions) {
          const std::vector<int64_t> all = session.moments();
          for (size_t i = std::min(before, all.size()); i < all.size(); ++i) sessions->mark(all[i]);
        }
        if (sound) tick.play(ini, settings.sound_replay_saved);
      }
      if (sessions) {
        if (session_game.handle() && WaitForSingleObject(session_game.handle(), 0) == WAIT_OBJECT_0) {
          session_leave();
          sessions->closed(session_game.pid());
          session_game.exited();
        }
        sessions->known_until(session.stream_ms() - kSpanMarginMs);
        if (a.link) news->send(*a.link);
      }
      if (g_requests.save) {
        g_requests.save = false;
        if (!saver.busy()) start_save();  // pressed again while saving: ignored
      }
      // Desktop, or AUTO with no game held: no game to wait for, so the first wait slot is left out
      // (replay_wait_slot maps the result back). AUTO's game changes with the requests, so the list is made each pass.
      const HANDLE waited_game = autom ? held.handle() : game;
      const HANDLE all_waits[] = {waited_game, session.ended_event(), session.window_lost_event(), saver.done()};
      const DWORD first = waited_game ? 0 : 1;
      const DWORD r = MsgWaitForMultipleObjectsEx(DWORD(std::size(all_waits)) - first, all_waits + first, kPollMs,
                                                  QS_ALLINPUT, MWMO_INPUTAVAILABLE);
      const int slot = replay_wait_slot(r - WAIT_OBJECT_0, waited_game != nullptr);
      if (slot == 0 && autom) {  // the requested game exited: never the end of an AUTO replay; the desktop below
        held.exited();
      } else if (slot == 0) {  // the game exited
        if (!a.link && !res.saved) {
          res.state = kReplayFailed;
          res.hr = E_ABORT;
        }
        break;
      }
      if (slot == 1) {  // a frame or sound write failed, or the disk ran low
        res.state = (session.warnings() & DiskFull) ? kReplayDiskFull : kReplayFailed;
        res.hr = E_FAIL;
        break;
      }
      // The window closed (destroyed: WGC's item Closed): frames keep repeating while the next one is found. A
      // minimised or hidden window is not closed: WGC just sends no frames, the last one repeats meanwhile, and the
      // capture resumes on the same window when it shows again (in GAMES a game that hides its window for good and
      // opens another is not followed, AUTO follows it; the first frame of a minimised start counts against the 5 s
      // below).
      if (slot == 2) {
        ResetEvent(session.window_lost_event());
        if (autom && on_game)
          game_lost = true;  // the game's window: film the desktop at once (below), not a search for the monitor
        else if (!lost_deadline)
          lost_deadline = GetTickCount64() + kWindowSearchMs;
      }
      if (slot == 3) {
        report(saver.take());
        if (!a.link) break;  // test: one save, then stop
      }
      if (slot == kReplayWaitMessage) {
        MSG msg;
        bool quit = false;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
          if (msg.message == WM_QUIT) quit = true;
          TranslateMessage(&msg);
          DispatchMessageW(&msg);
        }
        if (quit) break;
      }
      if (r == WAIT_FAILED) {
        res.state = kReplayFailed;
        res.hr = HRESULT_FROM_WIN32(GetLastError());
        break;
      }

      const ULONGLONG now = GetTickCount64();
      if (ring->failed()) {  // the sink's writes into the ring failed: nothing more can be kept
        res.hr = ring->error();
        const bool full =
            res.hr == HRESULT_FROM_WIN32(ERROR_DISK_FULL) || res.hr == HRESULT_FROM_WIN32(ERROR_HANDLE_DISK_FULL);
        res.state = full ? kReplayDiskFull : kReplayFailed;
        break;
      }
      if (!framed) {
        framed = session.got_frame();
        if (!framed && now - started >= kFirstFrameMs) {
          res.state = kReplayCantCapture;
          res.hr = E_FAIL;
          break;
        }
      }
      const auto main_monitor_taken = [&] {  // the new main monitor is the recorded one
        const std::vector<MonitorInfo> mons = enumerate_monitors(false);
        if (const std::optional<size_t> p = primary_monitor(mons)) recorded_monitor = mons[*p].id;
      };
      if (lost_deadline && now - last_search >= kPollMs) {
        last_search = now;
        if (screen) {  // the main monitor changed or went away: take the main monitor again
          session_leave();
          const HRESULT rh = autom ? session.film_screen() : session.retarget_primary();
          if (SUCCEEDED(rh)) {
            lost_deadline = 0;
            main_monitor_taken();
            if (autom) {
              session.set_program(0);  // the desktop's sound with its picture
              session.set_game(0);
            }
            report_phase(kReplayAutoDesktop);
          } else if ((rh == VideoSession::kResized && !autom) || now >= lost_deadline) {
            // Not a failure: the tray restarts it. AUTO keeps trying until the deadline even on a new size: leaving a
            // fullscreen game can show its display mode for a moment before the desktop's comes back.
            res.state = kReplayMonitorChanged;
            res.hr = E_FAIL;
            break;
          }
        } else {
          const HWND next = largest_window(a.pid);
          if (next && SUCCEEDED(session.retarget(next))) {
            lost_deadline = 0;
          } else if (now >= lost_deadline) {  // no window came back: stop for this game
            res.state = kReplayCantCapture;
            res.hr = E_FAIL;
            break;
          }
        }
      }
      // AUTO: the tray's newest request (or the test's schedule), acted on once the desktop has framed (so the 5 s
      // first-frame rule is about the desktop) and while the main monitor is not being looked for.
      if (autom) {
        if (!a.link) {
          const double secs = double(now - started) / 1000.0;
          if (a.game_at >= 0 && !game_sent && secs >= a.game_at) {
            game_sent = true;
            g_requests.target = a.test_game;
          }
          if (a.desktop_at >= 0 && !desktop_sent && secs >= a.desktop_at) {
            desktop_sent = true;
            g_requests.target = 0u;
          }
        }
        if (g_requests.target) pending = std::exchange(g_requests.target, std::nullopt);
      }
      // Given up on a game (no window came, or it sent no frame): only a slow re-check while it runs.
      if (autom && framed && !lost_deadline && auto_wants_look(aim, pending.has_value(), now)) {
        const std::optional<uint32_t> req = std::exchange(pending, std::nullopt);
        if (req) held.request(*req);
        const bool alive = held.alive();
        const HWND hwnd = alive ? largest_window(held.pid()) : nullptr;
        const bool lost = std::exchange(game_lost, false);  // as if gone: the desktop now, then look again
        AutoStep step = auto_step(aim, req, alive, uint64_t(reinterpret_cast<uintptr_t>(hwnd)), now, lost,
                                  on_game && session.got_frame());
        if (step == AutoStep::FilmGame) {
          session_leave();  // also when it fails: the monitor may be filmed then
          if (SUCCEEDED(session.film_window(reinterpret_cast<HWND>(uintptr_t(aim.window))))) {
            on_game = true;
            session.set_program(held.pid());  // the game's sound alone while its window is filmed
            session.set_game(held.pid());     // or, with SEPARATE TRACKS, on the Game track
          } else {
            // Not filmed: retried on the next passes while the retry window lasts. film_window left the old capture
            // running (or went back to the monitor itself), so only a game that was being filmed needs leaving.
            auto_film_failed(aim);
            if (on_game) step = AutoStep::FilmDesktop;
          }
        }
        if (step == AutoStep::FilmDesktop) {
          on_game = false;
          if (seen.filming) seen_until = now;
          seen.filming = false;
          seen_pid = 0;
          session_leave();
          const HRESULT rh = session.film_screen();
          if (SUCCEEDED(rh)) {
            main_monitor_taken();
            session.set_program(0);  // every program's sound again
            session.set_game(0);
            report_phase(kReplayAutoDesktop);
          } else {
            // Looked for as after a lost monitor, a new size too (a fullscreen game's display mode still being put
            // back): the replay ends only if the monitor is still not right when the search runs out.
            lost_deadline = now + kWindowSearchMs;
            last_search = now;
          }
        }
        // GAME only once the window has sent a frame: one that cannot be captured goes back to the desktop instead.
        if (on_game && aim.framed) {
          report_phase(kReplayAutoGame);
          if (seen_pid != held.pid()) {  // its clips go in its folder from its first frame on
            seen_pid = held.pid();
            seen.tracked = names.of_process(seen_pid);
            seen.filming = true;
          }
          if (!session_open) session_enter(seen_pid, seen.tracked, session.stream_ms() + kSpanMarginMs);
        }
      }
      // Another monitor became the main one: no lost event for that, so look now and then.
      if (screen && !a.monitor && now - last_primary_check >= kPrimaryCheckMs) {
        last_primary_check = now;
        const std::vector<MonitorInfo> mons = enumerate_monitors(false);
        const std::optional<size_t> p = primary_monitor(mons);
        if (p && mons[*p].id != recorded_monitor) {
          res.state = kReplayMonitorChanged;
          res.hr = E_FAIL;
          break;
        }
      }
      if (a.save_after >= 0 && !save_asked && double(now - started) >= a.save_after * 1000.0) {
        save_asked = true;
        g_requests.save = true;
      }
      if (a.link && a.link->tray_gone()) break;  // the tray went away (a crash): stop, the buffer goes too
    }

    // A Save posted together with the Stop (or just before the game exited) is still in the queue: read it.
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (a.mode == ReplayMode::Auto) session_leave();
    // Stop capture and encoding. On a Stop the tray hears at once that it may record; a running save finishes (and is
    // reported) before the writer and the ring go.
    session.stop();
    camera.stop();
    if (a.link && g_requests.stop) a.link->state(kReplayReleased);
    if (g_requests.save && res.state == 0 && !saver.busy() && !ring->failed()) {  // what was buffered until now
      g_requests.save = false;
      start_save();
    }
    saver.wait();
    if (saver.busy()) report(saver.take());
    session.abandon();
  }
  if (sessions) {
    sessions->stop();
    if (a.link) news->send(*a.link);
  }
  ring->delete_all();
}

// Everything but COM and the tray link: settings, the game, the window, the buffer, the run, and the buffer gone.
RunResult run(const RunArgs& a) {
  RunResult res;
  const Settings settings = load_settings(a.settings.empty() ? settings_path() : a.settings);  // read only
  const int minutes = clamp_replay_minutes(a.minutes > 0 ? a.minutes : settings.replay_minutes);
  if (!media_foundation_present()) {
    res.state = kReplayFailed;
    res.hr = HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    return res;
  }
  // One replay process at a time: another one (a stop still finishing its save) gets 5 s to exit before this one
  // touches the buffer; if it is still there, this one gives up and leaves the buffer alone.
  const HANDLE one = CreateMutexW(nullptr, FALSE, kReplayMutexName);
  const DWORD got = one ? WaitForSingleObject(one, kOtherReplayMs) : WAIT_FAILED;
  if (got != WAIT_OBJECT_0 && got != WAIT_ABANDONED) {
    if (one) CloseHandle(one);
    res.state = kReplayFailed;
    res.hr = HRESULT_FROM_WIN32(ERROR_BUSY);
    return res;
  }
  struct ReleaseOne {
    HANDLE h;
    ~ReleaseOne() {
      ReleaseMutex(h);
      CloseHandle(h);
    }
  } release_one{one};
  // Anti-cheat safety: waiting on the process and nothing more.
  HANDLE game = nullptr;  // desktop and AUTO: none
  CaptureTarget target{CaptureMode::Screen, {0, 0, 0, 0}, 0, 0, {}};
  uint64_t monitor_id = 0;  // desktop and AUTO: the id of the monitor captured
  if (replay_films_screen(a.mode)) {
    const std::vector<MonitorInfo> mons = enumerate_monitors(false);
    const std::optional<size_t> i = a.monitor ? (*a.monitor < mons.size() ? a.monitor : std::nullopt)
                                              : primary_monitor(mons);
    if (!i) {
      res.state = kReplayCantCapture;
      res.hr = E_FAIL;
      return res;
    }
    target.rect = mons[*i].bounds;
    target.monitors = {*i};
    monitor_id = mons[*i].id;
  } else {
    game = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, a.pid);
    if (!game) {
      res.state = kReplayFailed;
      res.hr = HRESULT_FROM_WIN32(GetLastError());
      return res;
    }
    const HWND hwnd = largest_window(a.pid);
    if (!hwnd) {
      CloseHandle(game);
      res.state = kReplayCantCapture;
      res.hr = E_FAIL;
      return res;
    }
    RectI wr = captured_window_rect(hwnd);
    if (wr.w() <= 0 || wr.h() <= 0) {
      const RECT fr = frame_bounds(hwnd);
      wr = {fr.left, fr.top, fr.right, fr.bottom};
    }
    target = CaptureTarget{CaptureMode::Window, wr, uint64_t(reinterpret_cast<uintptr_t>(hwnd)), a.pid, {}};
  }
  const uint64_t estimate = replay_estimate_bytes(settings.bitrate_mbps, minutes, sound_track_count(settings, true));

  if (a.buffer.empty() || !ensure_dir(a.buffer)) {
    if (game) CloseHandle(game);
    res.state = kReplayFailed;
    res.hr = HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
    return res;
  }
  empty_buffer(a.buffer);
  ULARGE_INTEGER free{};
  if (!GetDiskFreeSpaceExW(a.buffer.c_str(), &free, nullptr, nullptr) ||
      !replay_start_space_ok(free.QuadPart, estimate)) {
    res.state = kReplayDiskFull;
    res.hr = HRESULT_FROM_WIN32(ERROR_DISK_FULL);
  } else if (FAILED(res.hr = MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
    res.state = kReplayFailed;
  } else {
    // Media Foundation stays up until the ring and the joiner's objects are released.
    keep_replay(a, settings, game, target, minutes, estimate, monitor_id, res);
    MFShutdown();
  }
  empty_buffer(a.buffer);  // crash-proofing aside, the ring has deleted its files already
  RemoveDirectoryW(a.buffer.c_str());
  if (game) CloseHandle(game);
  return res;
}

wchar_t* hex(HRESULT hr, wchar_t (&buf)[16]) {
  swprintf_s(buf, L"0x%08lX", static_cast<unsigned long>(hr));
  return buf;
}

}  // namespace

int run_replay(uint32_t pid, ReplayMode mode, uint32_t no_session_pid) {
  if ((mode == ReplayMode::Games) != (pid != 0)) return 1;  // a game's pid for GAMES alone, never with the others
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  int rc = 0;
  {
    TrayLink link;
    link.self = create_ipc_window();
    link.tray = FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr);
    const uint64_t hello = reinterpret_cast<uintptr_t>(link.self);
    if (!link.send(kCopyReplayHello, &hello, sizeof hello)) {
      rc = 2;  // no tray started us: nobody could save or stop this buffer
    } else {
      RunArgs a;
      a.pid = pid;
      a.mode = mode;
      a.buffer = default_buffer_dir();
      a.link = &link;
      DWORD tray_pid = 0;
      if (link.tray) GetWindowThreadProcessId(link.tray, &tray_pid);
      a.tray_pid = tray_pid;
      a.no_session_pid = no_session_pid;
      const RunResult res = run(a);
      if (res.state == kReplayNoGpu || res.state == kReplayDiskFull || res.state == kReplayCantCapture ||
          res.state == kReplayFailed) {
        wchar_t line[96];
        swprintf_s(line, L"replay: stopped, state %u, hr=0x%08lX", res.state, static_cast<unsigned long>(res.hr));
        log_failure(line);
      }
      if (res.state != 0) {
        link.state(res.state);
        rc = 4;
      }
      // The buffer and its lock are free: the tray can start the next replay while this one's session is finished.
      link.state(kReplayFinishing);
      if (res.sessions) res.sessions->finish();
    }
    if (link.self) DestroyWindow(link.self);
  }
  CoUninitialize();
  return rc;
}

std::wstring run_replay_test(const ReplayTestArgs& args, int& rc) {
  rc = 3;
  wchar_t buf[16];
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
    return std::wstring(L"failed state=5 hr=") + hex(E_UNEXPECTED, buf);
  RunArgs a;
  const bool autom = args.mode == ReplayMode::Auto;
  a.pid = autom ? 0 : args.pid;
  a.mode = args.mode;
  a.monitor = args.monitor;
  a.test_game = autom ? args.pid : 0;
  a.game_at = autom ? args.game_at : -1;
  a.desktop_at = autom ? args.desktop_at : -1;
  a.minutes = args.minutes;
  a.buffer = args.buffer;
  a.out = args.out;
  a.settings = args.settings;
  a.save_after = args.save_after;
  a.tray_pid = args.exclude_pid;
  a.sessions_root = args.sessions_root;
  const RunResult res = run(a);
  if (res.sessions) res.sessions->finish();
  CoUninitialize();
  if (res.saved && SUCCEEDED(res.save.hr)) {
    rc = 0;
    return L"saved=" + std::wstring(res.save.msg.path) + L" ms=" + std::to_wstring(res.save.msg.duration_ms) +
           L" bytes=" + std::to_wstring(res.save.msg.bytes);
  }
  if (res.saved) return std::wstring(L"failed state=0 hr=") + hex(res.save.hr, buf);
  return L"failed state=" + std::to_wstring(res.state) + L" hr=" + hex(res.hr, buf);
}

}  // namespace javil
