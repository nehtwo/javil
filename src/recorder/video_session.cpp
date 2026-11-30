// VideoSession: wires capture, compositor and encoder together and runs the constant-frame-rate pacing thread.
#include "recorder/video_session.h"

#include <windows.h>

#include <mfapi.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <thread>

#include "core/format.h"
#include "core/video_logic.h"
#include "recorder/recorder_main.h"
#include "recorder/video_parts.h"

namespace javil {

namespace {

constexpr ULONGLONG kMinFreeBytes = 200ull * 1024 * 1024;
constexpr ULONGLONG kStartupBudgetMs = 2000;

std::wstring folder_of(const std::wstring& path) {
  wchar_t full[MAX_PATH * 4];
  wchar_t* name = nullptr;
  const DWORD n = GetFullPathNameW(path.c_str(), DWORD(std::size(full)), full, &name);
  if (n == 0 || n >= std::size(full) || !name) return path;
  return std::wstring(full, size_t(name - full));
}

}  // namespace

struct VideoSession::Impl {
  video::Gpu gpu;
  video::Compositor compositor;
  video::Capture capture;
  video::Encoder encoder;
  bool mf_started = false;
  bool finalized = false;
  bool saved = false;
  std::wstring folder;
  int64_t qpc_start = 0;
  int64_t qpc_freq = 1;
  EncodeChoice choice{{0, 0}, 0};
  std::atomic<uint32_t> warnings{0};
  std::atomic<bool> ended{false};
  HANDLE ended_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::thread pacer;

  ~Impl() {
    CloseHandle(ended_event);
    CloseHandle(stop_event);
  }

  void end(uint32_t warning) {
    warnings |= warning;
    ended = true;
    SetEvent(ended_event);
  }

  bool disk_low() const {
    ULARGE_INTEGER free{};
    return GetDiskFreeSpaceExW(folder.c_str(), &free, nullptr, nullptr) && free.QuadPart < kMinFreeBytes;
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
    HRESULT hr = S_OK;
    for (int64_t t = from; t <= tick && SUCCEEDED(hr); ++t) {
      const ULONGLONG left = catching_up ? startup_deadline - std::min(GetTickCount64(), startup_deadline) : 0;
      hr = encoder.write(compositor, t, DWORD(left));
    }
    if (FAILED(hr)) {  // keep what is written, stop, and say so
      wchar_t msg[96];
      swprintf_s(msg, L"javil: frame write failed at tick %lld, hr=0x%08lX\n", static_cast<long long>(tick),
                 static_cast<unsigned long>(hr));
      OutputDebugStringW(msg);
      end(write_failure_warning(hr));
      break;
    }
    if (catching_up && from == tick) catching_up = false;  // one on-time tick: caught up
    next = tick + 1;
    if (now.QuadPart - last_disk_check >= qpc_freq) {
      last_disk_check = now.QuadPart;
      if (disk_low()) {
        end(DiskFull);
        break;
      }
    }
  }
  if (timer) CloseHandle(timer);
  CoUninitialize();
}

VideoSession::VideoSession() : impl_(std::make_unique<Impl>()) {}

VideoSession::~VideoSession() {
  stop();
  impl_->capture.stop();
  impl_->encoder.abandon();
  if (impl_->mf_started) MFShutdown();
}

HRESULT VideoSession::start(const CaptureTarget& target, const Settings& settings, const std::wstring& out_path,
                            int64_t qpc_start) {
  Impl& s = *impl_;
  s.folder = folder_of(out_path);
  s.qpc_start = qpc_start;
  LARGE_INTEGER f{};
  QueryPerformanceFrequency(&f);
  s.qpc_freq = f.QuadPart;

  const std::vector<MonitorInfo> monitors = enumerate_monitors(true);
  for (size_t i : target.monitors) {
    if (i >= monitors.size()) return E_INVALIDARG;
    if (monitors[i].hdr) s.warnings |= Hdr;  // captured as SDR BGRA8 anyway
  }
  const bool window = target.mode == CaptureMode::Window;
  HMONITOR first_monitor = window ? MonitorFromWindow(reinterpret_cast<HWND>(target.hwnd), MONITOR_DEFAULTTONEAREST)
                           : target.monitors.empty() ? nullptr
                                                     : reinterpret_cast<HMONITOR>(monitors[target.monitors[0]].id);

  HRESULT hr = video::create_gpu(first_monitor, s.gpu);
  if (FAILED(hr)) return hr;
  if (FAILED(hr = s.capture.open(target, monitors))) return hr;
  const RectI rect = even_rect(target.rect);
  Size canvas{rect.w(), rect.h()};
  if (window) {
    const Size ws = s.capture.window_size();
    canvas = {ws.w & ~1, ws.h & ~1};
  }
  if (canvas.w < 2 || canvas.h < 2) return E_INVALIDARG;

  if (FAILED(hr = MFStartup(MF_VERSION, MFSTARTUP_LITE))) return hr;
  s.mf_started = true;
  bool stepped = false;
  const EncodeChoice want{output_size(canvas, settings.resolution), settings.fps};
  if (FAILED(hr = s.encoder.open(s.gpu, out_path, canvas, want, stepped))) return hr;
  if (stepped) s.warnings |= StepDown;
  s.choice = s.encoder.choice();

  // A window may grow while recording: room for the whole desktop, so its content is scaled rather than cropped.
  const RectI desk = desktop_bounds(monitors);
  hr = s.compositor.init(s.gpu, canvas, s.choice.out, window, {desk.w(), desk.h()});
  if (SUCCEEDED(hr)) hr = s.capture.start(s.gpu, s.compositor, [&s](uint32_t w) { s.end(w); }, s.choice.fps);
  if (FAILED(hr)) {
    s.capture.stop();
    s.encoder.abandon();
    DeleteFileW(out_path.c_str());
    return hr;
  }
  s.capture.wait_first_frames(1000);  // a covered or minimised window may send nothing; record black then
  s.pacer = std::thread([&s] { s.pace(); });
  return S_OK;
}

void VideoSession::stop() {
  Impl& s = *impl_;
  SetEvent(s.stop_event);
  if (s.pacer.joinable()) s.pacer.join();
  s.capture.stop();
  if (!s.finalized && s.encoder.writer()) {
    s.finalized = true;
    s.saved = SUCCEEDED(s.encoder.finalize());
    if (!s.saved && s.disk_low()) s.warnings |= DiskFull;
  }
}

uint32_t VideoSession::warnings() const { return impl_->warnings; }
EncodeChoice VideoSession::choice() const { return impl_->choice; }
IMFSinkWriter* VideoSession::writer() { return impl_->encoder.writer(); }
DWORD VideoSession::audio_stream_index() const { return DWORD(-1); }
bool VideoSession::saved() const { return impl_->saved; }
bool VideoSession::ended_by_source() const { return impl_->ended; }
HANDLE VideoSession::ended_event() const { return impl_->ended_event; }

}  // namespace javil
