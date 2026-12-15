// WASAPI capture: one event-driven thread per source, all pushing 48 kHz stereo float into one AudioMixer.
#include "recorder/audio_capture.h"

#include <windows.h>

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "core/format.h"
#include "media/audio_devices.h"

using Microsoft::WRL::ComPtr;

namespace javil {

namespace {

constexpr REFERENCE_TIME kBuffer = 10'000'000;  // 1 s: a late wake-up never loses sound
constexpr DWORD kOpenTimeoutMs = 3000;       // process loopback activation
constexpr ULONGLONG kOpenDeadlineMs = 6000;  // all sources together: start() gives up on the rest after this
constexpr int kSettlePackets = 8;           // packets placed by timestamp alone when a source starts
constexpr DWORD kLatePollMs = 2000;         // how often programs that were not running at the start are looked for
constexpr DWORD kPollExitWaitMs = 1500;      // stop() waits this long for that thread, then leaves it behind
// Mixer slots: the microphone, all system sound, then one for each program (up to kMaxAppExes).
enum : int { kMicSlot, kSystemSlot, kAppSlot0, kSlots = kAppSlot0 + int(kMaxAppExes) };

// What every source is converted to (process loopback takes it as is: it has no mix format of its own).
WAVEFORMATEX mix_format() {
  WAVEFORMATEX f{};
  f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
  f.nChannels = 2;
  f.nSamplesPerSec = kMixRate;
  f.wBitsPerSample = 32;
  f.nBlockAlign = 8;
  f.nAvgBytesPerSec = kMixRate * 8;
  return f;
}

std::vector<ProcessEntry> running_processes() {
  std::vector<ProcessEntry> procs;
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return procs;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
    procs.push_back({e.th32ProcessID, e.th32ParentProcessID, e.szExeFile});
  CloseHandle(snap);
  return procs;
}

// Processes with an active audio session on the default playback device.
std::vector<uint32_t> playing_pids() {
  std::vector<uint32_t> pids;
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<IMMDevice> speakers;
  ComPtr<IAudioSessionManager2> manager;
  ComPtr<IAudioSessionEnumerator> sessions;
  int count = 0;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))) ||
      FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &speakers)) ||
      FAILED(speakers->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                reinterpret_cast<void**>(manager.GetAddressOf()))) ||
      FAILED(manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&count)))
    return pids;
  for (int i = 0; i < count; ++i) {
    ComPtr<IAudioSessionControl> control;
    ComPtr<IAudioSessionControl2> control2;
    AudioSessionState state = AudioSessionStateInactive;
    DWORD pid = 0;
    if (SUCCEEDED(sessions->GetSession(i, &control)) && SUCCEEDED(control->GetState(&state)) &&
        state == AudioSessionStateActive && SUCCEEDED(control.As(&control2)) &&
        SUCCEEDED(control2->GetProcessId(&pid)) && pid != 0)
      pids.push_back(pid);
  }
  return pids;
}

// Signals an event when ActivateAudioInterfaceAsync completes. Agile: it is called on a worker thread.
class ActivateHandler final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
 public:
  ActivateHandler() : done_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
  HANDLE done() const { return done_; }

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
      *ppv = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
    } else if (riid == __uuidof(IAgileObject)) {
      *ppv = static_cast<IAgileObject*>(this);
    } else {
      *ppv = nullptr;
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG n = --refs_;
    if (n == 0) delete this;
    return n;
  }
  STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {
    SetEvent(done_);
    return S_OK;
  }

 private:
  ~ActivateHandler() { CloseHandle(done_); }
  std::atomic<ULONG> refs_{1};
  HANDLE done_;
};

// An IAudioClient that records `pid` and its child processes.
HRESULT activate_process_loopback(uint32_t pid, ComPtr<IAudioClient>& client) {
  AUDIOCLIENT_ACTIVATION_PARAMS params{};
  params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
  params.ProcessLoopbackParams.TargetProcessId = pid;
  params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
  PROPVARIANT pv{};  // points at `params`: never PropVariantClear it
  pv.vt = VT_BLOB;
  pv.blob.cbSize = sizeof params;
  pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
  ComPtr<ActivateHandler> handler;
  handler.Attach(new ActivateHandler);
  ComPtr<IActivateAudioInterfaceAsyncOperation> op;
  HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv,
                                           handler.Get(), &op);
  if (FAILED(hr)) return hr;
  if (WaitForSingleObject(handler->done(), kOpenTimeoutMs) != WAIT_OBJECT_0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
  HRESULT activated = E_FAIL;
  ComPtr<IUnknown> unknown;
  if (FAILED(hr = op->GetActivateResult(&activated, &unknown))) return hr;
  if (FAILED(activated)) return activated;
  return unknown.As(&client);
}

}  // namespace

struct AudioCapture::Impl : std::enable_shared_from_this<AudioCapture::Impl> {
  struct Source {
    // Opening -> Ready (the source thread finished opening; `hr` says how) or Opening -> Abandoned (wait_open() or
    // stop() gave up on it: never joined, never pumps). Both sides leave Opening with compare-exchange, so exactly
    // one of them wins.
    enum class State { Opening, Ready, Abandoned };
    AudioSource kind;
    int slot;
    uint32_t pid = 0;  // App only
    bool late = false;       // App only: opened while recording, not at the start
    ULONGLONG deadline = 0;  // late only: GetTickCount64 by which it must have opened
    bool fell_back = false;  // Mic only: the chosen microphone was not found, the default was opened
    HANDLE settled = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // wakes wait_open() when opening finishes
    std::atomic<HRESULT> hr{E_PENDING};
    std::atomic<State> state{State::Opening};
    std::thread thread;
    ~Source() { CloseHandle(settled); }
    // Opening -> `to`; false when the other side got there first.
    bool leave_opening(State to) {
      State expected = State::Opening;
      return state.compare_exchange_strong(expected, to);
    }
  };

  AudioMixer mixer{kSlots};
  std::atomic<uint32_t> warnings{0};
  HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  int64_t qpc_start = 0;
  int64_t qpc_freq = 1;
  int64_t start_100ns = 0;
  std::wstring mic_device;  // Settings::mic_device
  std::vector<std::shared_ptr<Source>> sources;  // opened at the start
  ULONGLONG open_deadline = 0;                    // GetTickCount64
  bool running = false;

  // APPLICATION SOUND: one source per program, the ones not running at the start found by poll() while recording.
  std::mutex app_mu;  // guards everything below up to poll_exited
  std::vector<std::wstring> app_entries;  // Settings::app_exes
  std::vector<bool> app_done;             // per entry: has a source, or one covers it
  std::vector<uint32_t> app_pids;         // processes with a source
  std::vector<std::shared_ptr<Source>> late;
  uint32_t window_pid = 0;
  int next_app_slot = kAppSlot0;
  bool app_stopping = false;
  bool app_polling = false;
  std::thread poll_thread;
  HANDLE poll_exited = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::atomic<bool> app_wanted{false};  // APPLICATION SOUND with programs chosen
  std::atomic<bool> app_found{false};   // at least one chosen program was running at some point

  ~Impl() {
    CloseHandle(stop_event);
    CloseHandle(poll_exited);
  }

  // Looks for the chosen programs not yet recorded and opens a source for each one found. `late`: while recording.
  void start_apps(bool is_late);
  void poll();

  HRESULT open(Source& src, HANDLE packet, ComPtr<IAudioClient>& client, ComPtr<IAudioCaptureClient>& capture);
  HRESULT pump(Source& src, HANDLE packet, IAudioCaptureClient* capture);
  void run(Source& src);
};

void AudioCapture::Impl::start_apps(bool is_late) {
  const std::vector<ProcessEntry> procs = running_processes();  // slow calls first, outside the lock
  const std::vector<uint32_t> playing = playing_pids();
  std::lock_guard lock(app_mu);
  if (app_stopping) return;
  const AppPlan plan = plan_app_sources(app_entries, window_pid, procs, playing, app_pids, app_done);
  for (size_t e : plan.covered) {
    app_done[e] = true;
    app_found = true;
  }
  for (const AppPick& pick : plan.open) {
    app_done[pick.entry] = true;  // one try: a program that cannot be opened is not retried
    app_found = true;
    app_pids.push_back(pick.pid);
    auto src = std::make_shared<Source>();
    src->kind = AudioSource::App;
    src->slot = next_app_slot++;
    src->pid = pick.pid;
    src->late = is_late;
    if (is_late) {
      src->deadline = GetTickCount64() + kOpenDeadlineMs;
      src->thread = std::thread([self = shared_from_this(), src] { self->run(*src); });
      late.push_back(std::move(src));
    } else {
      sources.push_back(std::move(src));  // started by open() with the others
    }
  }
}

void AudioCapture::Impl::poll() {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  while (WaitForSingleObject(stop_event, kLatePollMs) == WAIT_TIMEOUT) {
    bool pending = false;
    {
      std::lock_guard lock(app_mu);
      for (bool d : app_done) pending = pending || !d;
    }
    if (pending) start_apps(true);
    bool opening = false;
    {
      std::lock_guard lock(app_mu);
      const ULONGLONG now = GetTickCount64();
      for (auto& src : late) {
        if (src->state != Source::State::Opening) continue;
        if (now > src->deadline && src->leave_opening(Source::State::Abandoned))  // given up on: never pumps
          warnings |= audio_open_warning(AudioSource::App, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        else
          opening = true;
      }
      pending = false;
      for (bool d : app_done) pending = pending || !d;
    }
    if (!pending && !opening) break;  // nothing left to wait for
  }
  if (SUCCEEDED(co)) CoUninitialize();
  SetEvent(poll_exited);
}

HRESULT AudioCapture::Impl::open(Source& src, HANDLE packet, ComPtr<IAudioClient>& client,
                                 ComPtr<IAudioCaptureClient>& capture) {
  HRESULT hr;
  DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
  if (src.kind == AudioSource::App) {
    if (FAILED(hr = activate_process_loopback(src.pid, client))) return hr;
    flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;  // our fixed format, no conversion flags
  } else {
    ComPtr<IMMDevice> device;
    const bool mic = src.kind == AudioSource::Mic;
    if (mic) {
      if (FAILED(hr = open_capture_device(mic_device, &device, &src.fell_back))) return hr;
    } else {
      ComPtr<IMMDeviceEnumerator> devices;
      if (FAILED(hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&devices))))
        return hr;
      if (FAILED(hr = devices->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return hr;
    }
    if (FAILED(hr = device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                     reinterpret_cast<void**>(client.GetAddressOf()))))
      return hr;
    flags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (!mic) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
  }
  const WAVEFORMATEX format = mix_format();
  if (FAILED(hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kBuffer, 0, &format, nullptr))) return hr;
  if (FAILED(hr = client->SetEventHandle(packet))) return hr;
  if (FAILED(hr = client->GetService(IID_PPV_ARGS(&capture)))) return hr;
  return client->Start();
}

// Moves every packet into the mixer until stopped. Fails when the device goes away.
HRESULT AudioCapture::Impl::pump(Source& src, HANDLE packet, IAudioCaptureClient* capture) {
  std::vector<float> zeros;
  int64_t expected = -1;  // where the previous packet ended
  int packets = 0;        // pushed so far
  const HANDLE waits[] = {stop_event, packet};
  for (;;) {
    if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) return S_OK;
    for (;;) {
      BYTE* data = nullptr;
      UINT32 frames = 0;
      DWORD flags = 0;
      UINT64 qpc_100ns = 0;
      HRESULT hr = capture->GetBuffer(&data, &frames, &flags, nullptr, &qpc_100ns);
      if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
      if (FAILED(hr)) return hr;
      LARGE_INTEGER now{};
      QueryPerformanceCounter(&now);
      // The timestamp is when the first frame was recorded. If it is missing or far from when the packet arrived,
      // the arrival time stands in for it.
      const int64_t arrived = qpc_to_frames(now.QuadPart - qpc_start, qpc_freq) - int64_t(frames);
      int64_t stamped = qpc_to_frames(int64_t(qpc_100ns) - start_100ns, 10'000'000);
      if ((flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || qpc_100ns == 0 || stamped < arrived - kMixRate ||
          stamped > arrived + kMixRate)
        stamped = arrived;
      // The first packets go where their timestamps say: a stream's first packet is often short, and following the
      // drift one frame a packet from there would bend the pitch for seconds.
      const int64_t at = place_packet(stamped, packets < kSettlePackets ? -1 : expected, (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0);
      if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
        zeros.assign(size_t(frames) * 2, 0.0f);
        mixer.push(src.slot, at, zeros.data(), frames);
      } else {
        mixer.push(src.slot, at, reinterpret_cast<const float*>(data), frames);
      }
      expected = at + int64_t(frames);
      ++packets;
      if (FAILED(hr = capture->ReleaseBuffer(frames))) return hr;
    }
  }
}

void AudioCapture::Impl::run(Source& src) {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const HANDLE packet = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    HRESULT hr = packet ? open(src, packet, client, capture) : HRESULT_FROM_WIN32(GetLastError());
    src.hr = hr;
    const bool kept = src.leave_opening(Impl::Source::State::Ready);  // false: given up on, so never pump
    SetEvent(src.settled);
    if (FAILED(hr) && kept && src.late) warnings |= audio_open_warning(src.kind, hr);  // wait_open() does not see it
    if (SUCCEEDED(hr) && kept) {
      if (src.fell_back) warnings |= MicFallback;  // only once the default actually runs
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
      if (FAILED(pump(src, packet, capture.Get()))) warnings |= AudioFailed;  // e.g. the device was unplugged
    }
    if (client) client->Stop();
  }
  if (packet) CloseHandle(packet);
  if (SUCCEEDED(co)) CoUninitialize();
}

AudioCapture::AudioCapture() : impl_(std::make_shared<Impl>()) {}

AudioCapture::~AudioCapture() { stop(); }

void AudioCapture::open(const Settings& settings, const CaptureTarget& target, int64_t qpc_start) {
  Impl& s = *impl_;
  LARGE_INTEGER f{};
  QueryPerformanceFrequency(&f);
  s.qpc_freq = f.QuadPart;
  s.qpc_start = qpc_start;
  s.start_100ns = qpc_to_100ns(qpc_start, s.qpc_freq);
  s.mic_device = settings.mic_device;

  auto add = [&s](AudioSource kind, int slot, uint32_t pid) {
    auto src = std::make_shared<Impl::Source>();
    src->kind = kind;
    src->slot = slot;
    src->pid = pid;
    s.sources.push_back(std::move(src));
  };
  if (settings.mic) add(AudioSource::Mic, kMicSlot, 0);
  if (settings.system_sound) add(AudioSource::System, kSystemSlot, 0);
  if (settings.app_sound) {
    s.app_entries = clean_app_exes(settings.app_exes);
    s.window_pid = target.pid;
    s.app_done.assign(s.app_entries.size(), false);
    s.app_wanted = !s.app_entries.empty();
    if (s.app_wanted) s.start_apps(false);
  }

  // All sources open in parallel. Each thread shares ownership of everything it touches, so one stuck in the audio
  // stack can be left behind (detached) without blocking stop() or touching freed memory.
  s.open_deadline = GetTickCount64() + kOpenDeadlineMs;
  for (auto& src : s.sources) src->thread = std::thread([self = impl_, src] { self->run(*src); });
  // Programs not running yet are looked for every few seconds while recording.
  bool pending = false;
  for (bool d : s.app_done) pending = pending || !d;
  if (pending) {
    s.app_polling = true;
    s.poll_thread = std::thread([self = impl_] { self->poll(); });
  }
}

HRESULT AudioCapture::wait_open() {
  Impl& s = *impl_;
  for (auto& src : s.sources) {
    const ULONGLONG now = GetTickCount64();
    WaitForSingleObject(src->settled, DWORD(s.open_deadline > now ? s.open_deadline - now : 0));
    if (src->leave_opening(Impl::Source::State::Abandoned)) {  // still opening at the deadline
      s.warnings |= audio_open_warning(src->kind, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
      continue;
    }
    if (src->state == Impl::Source::State::Abandoned) continue;  // stop() gave up on it already
    const HRESULT hr = src->hr;
    if (FAILED(hr)) {
      wchar_t msg[96];
      swprintf_s(msg, L"javil: audio source %d failed to open, hr=0x%08lX\n", int(src->kind),
                 static_cast<unsigned long>(hr));
      OutputDebugStringW(msg);
      s.warnings |= audio_open_warning(src->kind, hr);
    } else {
      s.running = true;
    }
  }
  // A program that starts later still records, so with one to wait for the file gets its sound track.
  return s.running || s.app_polling ? S_OK : S_FALSE;
}

void AudioCapture::stop() {
  Impl& s = *impl_;
  {
    std::lock_guard lock(s.app_mu);
    s.app_stopping = true;  // from here on no source is added
  }
  SetEvent(s.stop_event);
  if (s.poll_thread.joinable()) {
    if (WaitForSingleObject(s.poll_exited, kPollExitWaitMs) == WAIT_OBJECT_0)
      s.poll_thread.join();
    else
      s.poll_thread.detach();  // stuck in the audio stack: it shares ownership of its state
  }
  std::vector<std::shared_ptr<Impl::Source>> all = s.sources;
  {
    std::lock_guard lock(s.app_mu);
    all.insert(all.end(), s.late.begin(), s.late.end());
  }
  for (auto& src : all) {
    if (!src->thread.joinable()) continue;
    // Still opening (stop() before wait_open() finished), or given up on: it exits on its own if opening ever
    // returns, and never pumps.
    if (src->leave_opening(Impl::Source::State::Abandoned) || src->state == Impl::Source::State::Abandoned)
      src->thread.detach();
    else
      src->thread.join();
  }
}

uint32_t AudioCapture::warnings() const {
  // Only when none of the chosen programs was running at any time of the recording.
  const bool none = impl_->app_wanted && !impl_->app_found;
  return impl_->warnings | (none ? uint32_t(AppNotRunning) : 0u);
}
AudioMixer& AudioCapture::mixer() { return impl_->mixer; }

}  // namespace javil
