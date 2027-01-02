// VideoSession: wires capture, compositor and encoder together and runs the constant-frame-rate pacing thread.
#include "recorder/video_session.h"

#include <windows.h>

#include <mfapi.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <thread>
#include <utility>

#include "core/audio_mix.h"
#include "core/camera_logic.h"
#include "core/failure_log.h"
#include "core/format.h"
#include "core/ipc.h"
#include "core/moments.h"
#include "core/replay_logic.h"
#include "core/selection.h"
#include "core/session_logic.h"
#include "core/sound_groups.h"
#include "core/track_names.h"
#include "core/video_logic.h"
#include "media/camera.h"
#include "recorder/audio_capture.h"
#include "recorder/recorder_main.h"
#include "recorder/video_parts.h"

namespace javil {

namespace {

constexpr ULONGLONG kMinFreeBytes = 200ull * 1024 * 1024;
constexpr ULONGLONG kStartupBudgetMs = 2000;
// The encoder side writes sound this far behind real time, so every source's packets have arrived.
constexpr int64_t kAudioLagFrames = kMixRate / 5;  // 200 ms

std::wstring folder_of(const std::wstring& path) {
  wchar_t full[MAX_PATH * 4];
  wchar_t* name = nullptr;
  const DWORD n = GetFullPathNameW(path.c_str(), DWORD(std::size(full)), full, &name);
  if (n == 0 || n >= std::size(full) || !name) return path;
  return std::wstring(full, size_t(name - full));
}

}  // namespace

struct VideoSession::Impl {
  // First member, so it is destroyed last: MFShutdown runs only once every MF object below is released.
  struct MfScope {
    bool started = false;
    ~MfScope() {
      if (started) MFShutdown();
    }
  } mf;
  video::Gpu gpu;
  video::Compositor compositor;
  std::unique_ptr<video::Capture> capture = std::make_unique<video::Capture>();  // a new one per retarget
  video::Encoder encoder;
  AudioCapture audio;
  bool has_audio = false;  // the file has an audio stream
  std::vector<int> stems;  // mixer slots with a track of their own after the mix; set at begin()
  std::vector<int64_t> moments;  // ms from qpc_start
  std::vector<std::wstring> track_names;  // of the file's sound tracks; set at begin()
  std::vector<float> mix;  // the pacing thread's scratch
  std::vector<std::vector<float>> stem_frames;
  Camera* camera = nullptr;  // drawn into the video while set; the pacing thread's once started
  CameraFrame camera_frame;  // the pacing thread's scratch
  // Replay only: a camera that fails or stalls is closed and opened again later (camera_retry_delay_ms), the video
  // going on without it meanwhile. All of it on the pacing thread, which alone touches the camera once running.
  bool camera_retry = false, camera_waiting = false;
  std::wstring camera_link;
  int camera_w = 0, camera_h = 0, camera_failures = 0, camera_reopens = 0;  // reopens: of this run, never reset
  uint64_t camera_retry_at = 0;
  int64_t video_end_tick = 0;  // the tick after the last one written; the pacing thread's, read after the join
  std::atomic<bool> running{false};  // start() succeeded: enable_marks and set_marks reach the compositor
  bool finalized = false;
  bool saved = false;
  std::wstring folder;
  std::wstring out_path;  // a recording's file; empty for a replay
  int64_t qpc_start = 0;
  int64_t qpc_freq = 1;
  EncodeChoice choice{{0, 0}, 0};
  bool hardware = false;
  std::atomic<uint32_t> warnings{0};
  std::atomic<bool> ended{false};
  HANDLE ended_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::thread pacer;
  // Replay: no finalize, and a closed window only signals window_lost (the pacing thread goes on).
  bool replay = false;
  bool file_opened = false;  // the encoder opened its output (a normal recording's file exists)
  uint32_t replay_pid = 0;
  uint32_t audio_exclude_pid = 0;  // replay: system sound without this process tree
  bool groups = false;             // the sound groups have the tracks after the mix (uses_sound_groups)
  bool replay_desktop = false;  // a replay of the main monitor (no game window), DESKTOP or AUTO
  bool replay_auto = false;     // AUTO: film_window / film_screen switch between the monitor and a game's window
  RectI replay_rect{};          // desktop replay: the monitor rect the canvas was made for
  HANDLE window_lost = CreateEventW(nullptr, TRUE, FALSE, nullptr);

  ~Impl() {
    CloseHandle(ended_event);
    CloseHandle(stop_event);
    CloseHandle(window_lost);
  }

  // What the capture calls when its window closes or a monitor goes away (under its mutex: no waiting here).
  std::function<void(uint32_t)> closed_handler() {
    if (replay) return [this](uint32_t) { SetEvent(window_lost); };
    return [this](uint32_t w) { end(w); };
  }

  HRESULT begin(const CaptureTarget& target, const Settings& settings, const video::EncoderTarget& file,
                const video::EncoderOptions& opt, int64_t start, Camera* cam);

  void end(uint32_t warning) {
    warnings |= warning;
    ended = true;
    SetEvent(ended_event);
  }

  bool disk_low() const {
    if (folder.empty()) return false;
    ULARGE_INTEGER free{};
    return GetDiskFreeSpaceExW(folder.c_str(), &free, nullptr, nullptr) && free.QuadPart < kMinFreeBytes;
  }

  // Pulls the mixer up to timeline frame `up_to` and writes it (silence where no source had sound).
  HRESULT write_audio_until(int64_t up_to) {
    AudioMixer& m = audio.mixer();
    const int64_t first = m.position();
    if (m.pull(up_to, mix, stems, stem_frames) == 0) return S_OK;
    const size_t have = encoder.audio_streams().size();  // fewer than asked when audio was refused: write what exists
    HRESULT hr = have > 0 ? encoder.write_audio(0, first, mix) : S_OK;
    for (size_t k = 0; k < stems.size() && SUCCEEDED(hr) && k + 1 < have; ++k)
      hr = encoder.write_audio(k + 1, first, stem_frames[k]);
    return hr;
  }

  // Before each frame: the camera's newest frame into the compositor, or, once it has failed, no camera.
  void poll_camera() {
    if (!camera) return;
    if (camera_retry) {
      poll_camera_retrying();
      return;
    }
    const HRESULT hr = camera->status();
    if (FAILED(hr)) {
      compositor.drop_camera();
      warnings |= camera_state(hr) == CameraState::Blocked ? CameraBlocked : CameraFailed;
      camera = nullptr;
      return;
    }
    if (camera->latest(camera_frame)) compositor.update_camera(camera_frame);
  }

  // A replay's camera: on a failure the device is closed (light off), the overlay hidden and, after the back-off, the
  // camera started again. No warning is raised: nothing is shown to the user.
  void poll_camera_retrying() {
    const uint64_t now = GetTickCount64();
    if (camera_waiting) {
      if (now < camera_retry_at) return;
      camera_waiting = false;
      ++camera_reopens;
      camera_frame = {};  // the new start counts its frames from 1 again
      camera->start(camera_link, camera_w, camera_h);
      return;
    }
    if (FAILED(camera->status())) {
      camera->stop();
      compositor.hide_camera();
      if (!camera_may_reopen(camera_reopens)) {  // it keeps failing: the replay goes on without it, light off
        camera = nullptr;
        return;
      }
      camera_retry_at = now + camera_retry_delay_ms(++camera_failures);
      camera_waiting = true;
      return;
    }
    if (camera->latest(camera_frame)) {
      compositor.update_camera(camera_frame);
      camera_failures = 0;
    }
  }

  void pace();
};

// One frame per tick: the latest canvas, scaled and converted, at sample time tick / fps (constant frame rate).
void VideoSession::Impl::pace() {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
  const int fps = choice.fps;
  int64_t next = 0;
  bool catching_up = true;
  const ULONGLONG startup_deadline = GetTickCount64() + kStartupBudgetMs;
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  int64_t last_disk_check = now.QuadPart;
  bool write_failed = false;
  for (;;) {
    const int64_t due = tick_due_qpc(next, qpc_start, qpc_freq, fps);
    QueryPerformanceCounter(&now);
    const HANDLE waits[] = {stop_event, ended_event, timer};
    DWORD r;
    if (due > now.QuadPart && timer) {
      LARGE_INTEGER rel;
      rel.QuadPart = -((due - now.QuadPart) * 10'000'000 / qpc_freq);  // relative, 100 ns
      if (rel.QuadPart == 0) rel.QuadPart = -1;
      SetWaitableTimer(timer, &rel, 0, nullptr, nullptr, FALSE);
      r = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
    } else {
      r = WaitForMultipleObjects(2, waits, FALSE, 0);
    }
    if (r == WAIT_OBJECT_0 || r == WAIT_OBJECT_0 + 1) break;  // stopped, or the source ended
    QueryPerformanceCounter(&now);
    const int64_t tick = tick_at(now.QuadPart, qpc_start, qpc_freq, fps);
    if (tick < next) continue;  // woke a little early
    // Start-up (device, encoder and first frame take a few hundred ms after qpc_start, more when the encoder steps
    // down) fills every tick since qpc_start with the first frame, waiting for the encoder, until it has caught up
    // or kStartupBudgetMs have passed. After that, a few missed ticks repeat the latest frame while the encoder has
    // frames to spare, and a longer gap is skipped: no backlog.
    const ULONGLONG ms_now = GetTickCount64();
    if (catching_up && ms_now >= startup_deadline) catching_up = false;
    const int64_t from = catch_up_from(next, tick, catching_up ? -1 : int64_t(video::Encoder::kMaxFrames));
    poll_camera();
    HRESULT hr = S_OK;
    for (int64_t t = from; t <= tick && SUCCEEDED(hr); ++t) {
      const ULONGLONG left = catching_up ? startup_deadline - std::min(GetTickCount64(), startup_deadline) : 0;
      hr = encoder.write(compositor, t, DWORD(left));
      if (hr == S_OK) video_end_tick = t + 1;  // S_FALSE: skipped, not in the file
    }
    if (FAILED(hr)) {  // keep what is written, stop, and say so
      wchar_t msg[96];
      swprintf_s(msg, L"javil: frame write failed at tick %lld, hr=0x%08lX\n", static_cast<long long>(tick),
                 static_cast<unsigned long>(hr));
      OutputDebugStringW(msg);
      log_failure(std::wstring(L"recording: ") + (msg + 7));  // "frame write failed ..." without "javil: "
      end(write_failure_warning(hr, disk_low()));
      write_failed = true;
      break;
    }
    if (catching_up && from == tick) catching_up = false;  // one on-time tick: caught up
    next = tick + 1;
    if (has_audio) {  // the sound up to kAudioLagFrames ago, never past the video written so far
      const int64_t lagged = qpc_to_frames(now.QuadPart - qpc_start, qpc_freq) - kAudioLagFrames;
      hr = write_audio_until(std::min(lagged, video_end_tick * kMixRate / fps));
      if (FAILED(hr)) {
        wchar_t msg[96];
        swprintf_s(msg, L"javil: audio write failed, hr=0x%08lX\n", static_cast<unsigned long>(hr));
        OutputDebugStringW(msg);
        log_failure(std::wstring(L"recording: ") + (msg + 7));
        end(write_failure_warning(hr, disk_low()));
        write_failed = true;
        break;
      }
    }
    if (now.QuadPart - last_disk_check >= qpc_freq) {
      last_disk_check = now.QuadPart;
      if (disk_low()) {
        end(DiskFull);
        break;
      }
    }
  }
  // Stopped (or the source ended) before the first tick was written: one frame, so the file can be finalized.
  if (video_end_tick == 0 && !write_failed && encoder.write(compositor, 0, DWORD(kStartupBudgetMs)) == S_OK)
    video_end_tick = 1;
  if (timer) CloseHandle(timer);
  CoUninitialize();
}

VideoSession::VideoSession() : impl_(std::make_unique<Impl>()) {}

VideoSession::~VideoSession() {
  stop();
  impl_->capture->stop();
  impl_->encoder.abandon();
  // MFShutdown runs when impl_ is destroyed, after every other member (Impl::mf).
}

HRESULT VideoSession::start(const CaptureTarget& target, const Settings& settings, const std::wstring& out_path,
                            int64_t qpc_start, Camera* camera) {
  impl_->folder = folder_of(out_path);
  impl_->out_path = out_path;
  video::EncoderOptions opt;
  opt.allow_hardware = settings.encoder == VideoEncoder::Gpu;
  const HRESULT hr = impl_->begin(target, settings, video::EncoderTarget{out_path}, opt, qpc_start, camera);
  if (FAILED(hr) && impl_->file_opened) DeleteFileW(out_path.c_str());  // a partial file of this session only
  return hr;
}

HRESULT VideoSession::start_replay(const CaptureTarget& window, const Settings& settings, IMFByteStream* ring,
                                   int64_t qpc_start, const std::wstring& buffer_dir, Camera* camera, ReplayMode mode,
                                   uint32_t exclude_pid, std::shared_ptr<PictureTimes> times) {
  Impl& s = *impl_;
  const bool desktop = replay_films_screen(mode);  // AUTO starts on the main monitor, as DESKTOP
  s.replay_auto = mode == ReplayMode::Auto;
  if (!ring || window.mode != (desktop ? CaptureMode::Screen : CaptureMode::Window) || window.monitors.size() != (desktop ? 1u : 0u))
    return E_INVALIDARG;
  s.replay = true;
  s.replay_desktop = desktop;
  s.replay_rect = even_rect(window.rect);
  s.replay_pid = window.pid;
  s.folder = buffer_dir;
  const Settings sound = replay_sound_settings(settings, desktop);
  s.audio_exclude_pid = sound.system_sound ? exclude_pid : 0;
  if (!desktop) s.audio.set_game(window.pid);
  video::EncoderTarget target;
  target.fragmented = ring;
  video::EncoderOptions opt;
  opt.allow_software = false;
  opt.times = std::move(times);
  opt.gop_seconds = 1;  // one keyframe a second at the rate that opened
  return s.begin(window, sound, target, opt, qpc_start, camera);
}

HRESULT VideoSession::Impl::begin(const CaptureTarget& target, const Settings& settings,
                                  const video::EncoderTarget& file, const video::EncoderOptions& opt,
                                  int64_t start, Camera* cam) {
  Impl& s = *this;
  s.qpc_start = start;
  LARGE_INTEGER f{};
  QueryPerformanceFrequency(&f);
  s.qpc_freq = f.QuadPart;

  const std::vector<MonitorInfo> monitors = enumerate_monitors(true);
  for (size_t i : target.monitors) {
    if (i >= monitors.size()) return E_INVALIDARG;
    if (monitors[i].hdr) s.warnings |= Hdr;  // captured as SDR BGRA8 anyway
  }

  // Sound first, so the timeline from qpc_start is real sound. The sources open while the GPU, capture and Media
  // Foundation are set up below; only the encoder waits for them (it needs to know whether there is sound), so a
  // slow or hung audio device never delays those steps. Stopped again if anything below fails.
  // With the sound groups the mix must have every program that gets a track, so it needs the process loopback, which
  // hears every playback device (the endpoint's hears the default one only): without the tray's sounds, or this
  // process's own when no tray runs.
  s.groups = uses_sound_groups(settings);
  if (s.groups && s.audio_exclude_pid == 0) {
    DWORD pid = 0;
    if (const HWND tray = FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr))
      GetWindowThreadProcessId(tray, &pid);
    s.audio_exclude_pid = pid != 0 ? pid : GetCurrentProcessId();
  }
  s.audio.open(settings, target, start, s.audio_exclude_pid);
  bool started = false;
  struct StopAudioUnlessStarted {
    AudioCapture& audio;
    const bool& started;
    ~StopAudioUnlessStarted() {
      if (!started) audio.stop();
    }
  } audio_guard{s.audio, started};
  const bool window = target.mode == CaptureMode::Window;
  HMONITOR first_monitor = window ? MonitorFromWindow(reinterpret_cast<HWND>(target.hwnd), MONITOR_DEFAULTTONEAREST)
                           : target.monitors.empty() ? nullptr
                                                     : reinterpret_cast<HMONITOR>(monitors[target.monitors[0]].id);

  // A window that is gone by now closed; any other refusal from D3D11 or Windows.Graphics.Capture is the GPU path.
  const auto capture_failed = [&] {
    return window && !IsWindow(reinterpret_cast<HWND>(target.hwnd)) ? uint32_t(WindowClosed) : uint32_t(GpuFailed);
  };
  HRESULT hr = video::create_gpu(first_monitor, s.gpu);
  if (FAILED(hr)) {
    s.warnings |= GpuFailed;
    return hr;
  }
  if (FAILED(hr = s.capture->open(target, monitors))) {
    s.warnings |= capture_failed();
    return hr;
  }
  const RectI rect = even_rect(target.rect);
  Size canvas{rect.w(), rect.h()};
  if (window) {
    const Size ws = s.capture->window_size();
    canvas = {ws.w & ~1, ws.h & ~1};
  }
  if (canvas.w < 2 || canvas.h < 2) {  // an item with no size: capture refused this window, or it is gone
    if (window) s.warnings |= capture_failed();
    return E_INVALIDARG;
  }

  if (FAILED(hr = MFStartup(MF_VERSION, MFSTARTUP_LITE))) return hr;
  s.mf.started = true;
  s.has_audio = s.audio.wait_open() == S_OK;
  if (!s.has_audio) s.audio.stop();  // nothing will empty the mixer, which the groups' programs would go on filling
  s.stems = stem_slots(settings.separate_tracks, settings.mic, settings.system_sound, settings.app_sound,
                       settings.app_exes.size(), s.groups);
  bool stepped = false;
  const EncodeChoice want{output_size(canvas, settings.resolution), settings.fps, settings.bitrate_mbps};
  const int tracks = s.has_audio ? 1 + int(s.stems.size()) : 0;
  if (FAILED(hr = s.encoder.open(s.gpu, file, canvas, want, tracks, opt, stepped))) return hr;
  s.file_opened = true;
  if (stepped) s.warnings |= StepDown;
  if (s.encoder.audio_refused()) {  // recorded without sound
    s.warnings |= AudioFailed;
    s.audio.stop();
  }
  s.has_audio = !s.encoder.audio_streams().empty();
  s.track_names = sound_track_names(s.stems, settings.app_exes, s.encoder.audio_streams().size());
  s.choice = s.encoder.choice();
  s.hardware = s.encoder.hardware();

  // A window may grow while recording: room for the whole desktop, so its content is scaled rather than cropped.
  const RectI desk = desktop_bounds(monitors);
  // AUTO: the same room from the start, so a game's window can be filmed later at the monitor's size.
  hr = s.compositor.init(s.gpu, canvas, s.choice.out, window, {desk.w(), desk.h()}, s.replay_auto);
  if (SUCCEEDED(hr) && cam) {
    if (SUCCEEDED(s.compositor.enable_camera(s.gpu, settings.camera_aspect, settings.camera_size,
                                             settings.camera_corner))) {
      s.camera = cam;
    } else {  // e.g. no Direct2D on this device: the recording goes on without the camera
      s.compositor.drop_camera();
      s.warnings |= CameraFailed;
    }
  }
  if (SUCCEEDED(hr)) hr = s.capture->start(s.gpu, s.compositor, s.closed_handler(), s.choice.fps);
  if (FAILED(hr)) {
    s.warnings |= capture_failed();
    s.capture->stop();
    s.encoder.abandon();
    return hr;
  }
  s.capture->wait_first_frames(1000);  // a covered or minimised window may send nothing; record black then
  if (s.replay && s.camera) {  // opened only now that everything else started, so a failed start never lights it
    s.camera_retry = true;
    s.camera_link = settings.camera_device;
    s.camera_w = settings.camera_w;
    s.camera_h = settings.camera_h;
    s.camera->start(s.camera_link, s.camera_w, s.camera_h);
  }
  s.pacer = std::thread([&s] { s.pace(); });
  started = true;
  s.running = true;
  return S_OK;
}

void VideoSession::stop() {
  Impl& s = *impl_;
  s.running = false;  // enable_marks and set_marks do nothing from here on
  s.audio.stop();  // nothing reaches the mixer after this
  SetEvent(s.stop_event);
  if (s.pacer.joinable()) s.pacer.join();
  s.capture->stop();
  if (!s.finalized && !s.replay && s.encoder.writer()) {
    s.finalized = true;
    if (s.has_audio && s.choice.fps > 0) {  // the rest of the sound, padded with silence to the video's end
      const HRESULT hr = s.write_audio_until(s.video_end_tick * kMixRate / s.choice.fps);
      if (FAILED(hr)) s.warnings |= write_failure_warning(hr, s.disk_low());
    }
    s.saved = SUCCEEDED(s.encoder.finalize());
    if (!s.saved && s.disk_low()) s.warnings |= DiskFull;
    // The clip is whole without its track names, so failing to add them is only logged.
    if (s.saved && !s.track_names.empty() && !append_track_names(s.out_path, s.track_names))
      log_failure(L"recording: the sound track names could not be added");
    if (s.saved && !append_moments(s.out_path, moments_within(s.moments, 0, duration_ms(), kMomentGraceMs)))
      log_failure(L"recording: the marked moments could not be added");
  }
}

HRESULT VideoSession::retarget(HWND hwnd) {
  Impl& s = *impl_;
  if (!s.replay || !s.running) return E_UNEXPECTED;
  s.capture->stop();
  ResetEvent(s.window_lost);
  auto next = std::make_unique<video::Capture>();
  const uint64_t id = reinterpret_cast<uintptr_t>(hwnd);
  const CaptureTarget t{CaptureMode::Window, {0, 0, 0, 0}, id, s.replay_pid, {}};
  HRESULT hr = next->open(t, {});
  if (SUCCEEDED(hr)) {
    const Size ws = next->window_size();
    if (ws.w < 2 || ws.h < 2) hr = E_INVALIDARG;  // capture refused this window, or it is gone
  }
  if (SUCCEEDED(hr)) hr = next->start(s.gpu, s.compositor, s.closed_handler(), s.choice.fps);
  if (FAILED(hr)) {
    next->stop();
    return hr;
  }
  s.capture = std::move(next);  // the old one is stopped: none of its callbacks reach the compositor any more
  return S_OK;
}

HRESULT VideoSession::retarget_primary() {
  Impl& s = *impl_;
  if (!s.replay || !s.replay_desktop || !s.running) return E_UNEXPECTED;
  s.capture->stop();
  ResetEvent(s.window_lost);
  const std::vector<MonitorInfo> monitors = enumerate_monitors(true);
  const std::optional<size_t> p = primary_monitor(monitors);
  // The canvas and the encoder were made for the old size: a monitor of another size ends the replay (the tray starts
  // a new one at the new size).
  if (!p) return E_FAIL;
  if (monitors[*p].bounds.w() != s.replay_rect.w() || monitors[*p].bounds.h() != s.replay_rect.h())
    return kResized;
  auto next = std::make_unique<video::Capture>();
  const CaptureTarget t{CaptureMode::Screen, monitors[*p].bounds, 0, 0, {*p}};
  HRESULT hr = next->open(t, monitors);
  if (SUCCEEDED(hr)) hr = next->start(s.gpu, s.compositor, s.closed_handler(), s.choice.fps);
  if (FAILED(hr)) {
    next->stop();
    return hr;
  }
  s.capture = std::move(next);
  return S_OK;
}

HRESULT VideoSession::film_window(HWND hwnd) {
  Impl& s = *impl_;
  if (!s.replay || !s.replay_auto || !s.running) return E_UNEXPECTED;
  // The window's item first: one that cannot be captured leaves the current capture running.
  auto next = std::make_unique<video::Capture>();
  const uint64_t id = reinterpret_cast<uintptr_t>(hwnd);
  const CaptureTarget t{CaptureMode::Window, {0, 0, 0, 0}, id, 0, {}};
  HRESULT hr = next->open(t, {});
  if (SUCCEEDED(hr)) {
    const Size ws = next->window_size();
    if (ws.w < 2 || ws.h < 2) hr = E_INVALIDARG;  // capture refused this window, or it is gone
  }
  if (FAILED(hr)) return hr;
  s.capture->stop();
  ResetEvent(s.window_lost);
  // The old picture repeats until the window's first frame, which turns the letterbox on.
  s.compositor.set_window_mode(true);
  hr = next->start(s.gpu, s.compositor, s.closed_handler(), s.choice.fps);
  if (FAILED(hr)) {
    next->stop();
    if (FAILED(film_screen())) SetEvent(s.window_lost);  // the loop looks for the main monitor as after a lost one
    return hr;
  }
  s.capture = std::move(next);
  return S_OK;
}

HRESULT VideoSession::film_screen() {
  Impl& s = *impl_;
  if (!s.replay || !s.replay_auto || !s.running) return E_UNEXPECTED;
  // From the monitor's first frame on, the whole canvas again. Asked before the capture starts, so no frame of it is
  // letterboxed; when it fails no monitor frame comes, and the last picture repeats as it was shown.
  s.compositor.set_window_mode(false);
  return retarget_primary();
}

void VideoSession::set_program(uint32_t include_pid) {
  Impl& s = *impl_;
  if (!s.replay || !s.replay_auto || !s.running || !s.has_audio || s.groups) return;
  s.audio.set_program(include_pid);
}

void VideoSession::watch_game_lists(const std::wstring& ini) { impl_->audio.watch_game_lists(ini); }

void VideoSession::set_game(uint32_t pid) {
  Impl& s = *impl_;
  if (s.replay && s.running && s.groups) s.audio.set_game(pid);
}

HANDLE VideoSession::window_lost_event() const { return impl_->window_lost; }
bool VideoSession::got_frame() const { return impl_->capture->wait_first_frames(0); }

void VideoSession::abandon() {
  impl_->capture->stop();
  impl_->encoder.abandon();
}

bool VideoSession::enable_marks() {
  return impl_->running && SUCCEEDED(impl_->compositor.enable_marks(impl_->gpu));
}

void VideoSession::set_marks(std::shared_ptr<const MarksSnapshot> m) {
  if (!impl_->running || impl_->compositor.marks_failed()) return;
  impl_->compositor.set_marks(std::move(m));
}

uint32_t VideoSession::warnings() const {
  const uint32_t drawing = impl_->compositor.marks_failed() ? uint32_t(DrawingFailed) : 0u;
  return impl_->warnings | impl_->audio.warnings() | drawing;
}
EncodeChoice VideoSession::choice() const { return impl_->choice; }
bool VideoSession::hardware_encoder() const { return impl_->hardware; }
std::vector<std::wstring> VideoSession::track_names() const { return impl_->track_names; }

void VideoSession::add_moment(int64_t qpc) {
  Impl& s = *impl_;
  if (!s.running || qpc < s.qpc_start) return;
  if (s.moments.size() >= kMostMoments) s.moments.erase(s.moments.begin());  // a replay can run for days
  s.moments.push_back((qpc - s.qpc_start) * 1000 / s.qpc_freq);
}
int64_t VideoSession::stream_ms() const {
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return (now.QuadPart - impl_->qpc_start) * 1000 / impl_->qpc_freq;
}
std::vector<int64_t> VideoSession::moments() const { return impl_->moments; }
size_t VideoSession::audio_track_count() const { return impl_->encoder.audio_streams().size(); }
bool VideoSession::saved() const { return impl_->saved; }
int64_t VideoSession::duration_ms() const { return clip_duration_ms(impl_->video_end_tick, impl_->choice.fps); }
bool VideoSession::ended_by_source() const { return impl_->ended; }
HANDLE VideoSession::ended_event() const { return impl_->ended_event; }

}  // namespace javil
