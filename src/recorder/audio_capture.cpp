// WASAPI capture: one event-driven thread per source, all pushing 48 kHz stereo float into one AudioMixer.
#include "recorder/audio_capture.h"

#include <windows.h>

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/failure_log.h"
#include "core/format.h"
#include "core/mic_denoise.h"
#include "core/replay_watch.h"
#include "core/sound_groups.h"
#include "media/audio_devices.h"
#include "media/mic_model.h"
#include "tray/game_watch.h"

using Microsoft::WRL::ComPtr;

namespace javil {

namespace {

constexpr REFERENCE_TIME kBuffer = 10'000'000;  // 1 s: a late wake-up never loses sound
constexpr DWORD kOpenTimeoutMs = 3000;       // process loopback activation
constexpr ULONGLONG kOpenDeadlineMs = 6000;  // all sources together: start() gives up on the rest after this
constexpr int kSettlePackets = 8;           // packets of a late source placed by timestamp alone
constexpr DWORD kLatePollMs = 2000;         // how often the chosen programs are looked for again
constexpr DWORD kSoonMs = 250;              // the next look after a new session, or with no free slot for a program
constexpr DWORD kPollExitWaitMs = 300;       // stop() waits this long for that thread, then leaves it behind
static_assert(kGroupSlot0 == kAppSlot0 + int(kMaxAppExes), "mixer slots follow Settings::app_exes");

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
  for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
    uint64_t created = 0;
    // Only to tell a real parent from a reused pid: the creation time, which needs no more than this right.
    if (const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) {
      FILETIME c{}, x{}, k{}, u{};
      if (GetProcessTimes(h, &c, &x, &k, &u)) created = (uint64_t(c.dwHighDateTime) << 32) | c.dwLowDateTime;
      CloseHandle(h);
    }
    procs.push_back({e.th32ProcessID, e.th32ParentProcessID, e.szExeFile, created});
  }
  CloseHandle(snap);
  return procs;
}

// Is process `pid` still running? (SYNCHRONIZE only.)
bool process_alive(uint32_t pid) {
  const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!h) return false;
  const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
  CloseHandle(h);
  return alive;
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

// Signals an event when a program opens a sound session. Agile: it is called on a worker thread.
class SessionCreated final : public IAudioSessionNotification, public IAgileObject {
 public:
  explicit SessionCreated(HANDLE wake) {  // its own handle: a late call never signals a closed one
    DuplicateHandle(GetCurrentProcess(), wake, GetCurrentProcess(), &wake_, 0, FALSE, DUPLICATE_SAME_ACCESS);
  }
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioSessionNotification)) {
      *ppv = static_cast<IAudioSessionNotification*>(this);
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
  STDMETHODIMP OnSessionCreated(IAudioSessionControl*) override {
    if (wake_) SetEvent(wake_);
    return S_OK;
  }

 private:
  ~SessionCreated() {
    if (wake_) CloseHandle(wake_);
  }
  std::atomic<ULONG> refs_{1};
  HANDLE wake_ = nullptr;
};

// The programs with a sound session, playing or not, on every active playback device; signals `wake` when a new one
// appears. One MTA thread's, which destroys it before it leaves COM.
class SessionWatch {
 public:
  explicit SessionWatch(HANDLE wake) { created_.Attach(new SessionCreated(wake)); }
  ~SessionWatch() {
    for (Device& d : devices_) d.manager->UnregisterSessionNotification(created_.Get());
  }
  SessionWatch(const SessionWatch&) = delete;
  SessionWatch& operator=(const SessionWatch&) = delete;

  // nullopt: the devices could not be listed, which says nothing about the programs.
  std::optional<std::vector<uint32_t>> pids() {
    ComPtr<IMMDeviceCollection> list;
    UINT count = 0;
    if ((!enumerator_ && FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                                 IID_PPV_ARGS(&enumerator_)))) ||
        FAILED(enumerator_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list)) || FAILED(list->GetCount(&count)))
      return std::nullopt;
    std::vector<Device> now;
    for (UINT i = 0; i < count; ++i) {
      ComPtr<IMMDevice> device;
      LPWSTR id = nullptr;
      if (FAILED(list->Item(i, &device)) || FAILED(device->GetId(&id))) continue;
      Device d{id, nullptr};
      CoTaskMemFree(id);
      const auto known = std::find_if(devices_.begin(), devices_.end(), [&](const Device& o) { return o.id == d.id; });
      if (known != devices_.end()) {
        d.manager = std::move(known->manager);
        devices_.erase(known);
      } else if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                         reinterpret_cast<void**>(d.manager.GetAddressOf())))) {
        continue;
      } else {
        d.manager->RegisterSessionNotification(created_.Get());  // when refused, the regular look finds them
      }
      now.push_back(std::move(d));
    }
    for (Device& gone : devices_) gone.manager->UnregisterSessionNotification(created_.Get());
    devices_ = std::move(now);

    std::vector<uint32_t> pids;
    for (auto it = devices_.begin(); it != devices_.end();) {
      ComPtr<IAudioSessionEnumerator> sessions;
      int n = 0;
      if (FAILED(it->manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&n))) {
        it->manager->UnregisterSessionNotification(created_.Get());  // set up again on the next look
        it = devices_.erase(it);
        continue;
      }
      for (int i = 0; i < n; ++i) {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> control2;
        AudioSessionState state = AudioSessionStateExpired;
        DWORD pid = 0;
        if (SUCCEEDED(sessions->GetSession(i, &control)) && SUCCEEDED(control->GetState(&state)) &&
            state != AudioSessionStateExpired && SUCCEEDED(control.As(&control2)) &&
            SUCCEEDED(control2->GetProcessId(&pid)) && pid != 0)
          pids.push_back(pid);
      }
      ++it;
    }
    return pids;
  }

 private:
  struct Device {
    std::wstring id;
    ComPtr<IAudioSessionManager2> manager;
  };
  ComPtr<IMMDeviceEnumerator> enumerator_;
  ComPtr<SessionCreated> created_;
  std::vector<Device> devices_;
};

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

// An IAudioClient that records `pid` and its child processes, or (exclude) every program but those; the latter follows
// the default playback device.
HRESULT activate_process_loopback(uint32_t pid, bool exclude, ComPtr<IAudioClient>& client) {
  AUDIOCLIENT_ACTIVATION_PARAMS params{};
  params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
  params.ProcessLoopbackParams.TargetProcessId = pid;
  params.ProcessLoopbackParams.ProcessLoopbackMode = exclude ? PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
                                                              : PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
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
    uint64_t created = 0;    // App only: creation time of the process
    bool late = false;       // opened while recording, not at the start (App, or a System source of set_program)
    bool quiet = false;      // never sets a warning: made by set_program, or for a sound group (the mix has its sound)
    uint32_t include_pid = 0;  // System only: record this process tree alone (set_program); 0: the session's own
    std::atomic<bool> finished{false};  // the thread is done
    std::atomic<bool> retired{false};   // stopped on purpose: a source of a parent process records it
    HANDLE stop_ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // stops this source alone
    ULONGLONG deadline = 0;  // late only: GetTickCount64 by which it must have opened
    bool fell_back = false;  // Mic only: the chosen microphone was not found, the default was opened
    HANDLE settled = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // wakes wait_open() when opening finishes
    std::atomic<HRESULT> hr{E_PENDING};
    std::atomic<State> state{State::Opening};
    std::thread thread;
    ~Source() {
      CloseHandle(settled);
      CloseHandle(stop_ev);
    }
    // Opening -> `to`; false when the other side got there first.
    bool leave_opening(State to) {
      State expected = State::Opening;
      return state.compare_exchange_strong(expected, to);
    }
  };

  AudioMixer mixer{kAudioSlots};
  std::atomic<uint32_t> warnings{0};
  HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  int64_t qpc_start = 0;
  int64_t qpc_freq = 1;
  int64_t start_100ns = 0;
  std::wstring mic_device;  // Settings::mic_device
  bool denoise = false;     // Settings::noise_suppression: the microphone goes through the filter
  uint32_t exclude_pid = 0;  // system sound without this process tree (0: the whole endpoint)
  std::vector<std::shared_ptr<Source>> sources;  // opened at the start
  ULONGLONG open_deadline = 0;                    // GetTickCount64
  bool running = false;

  // APPLICATION SOUND: one source per process tree, looked for again every few seconds while recording.
  std::mutex app_mu;  // guards everything below up to poll_exited, except what poll() is said to own
  std::vector<std::wstring> app_entries;  // Settings::app_exes
  std::vector<std::shared_ptr<Source>> app_srcs;  // every app source made, those of the start included
  std::vector<std::shared_ptr<Source>> late;      // the ones made while recording (for stop())
  std::vector<LiveSource> tried_hist;             // processes whose source ended on its own
  uint32_t window_pid = 0;
  bool app_stopping = false;
  bool app_polling = false;
  // set_program: the source now in the SYSTEM slot (null without SYSTEM SOUND), the pid it includes (0: the
  // session's own), and the System sources set_program made (the retired ones until they are joined, for stop()).
  std::shared_ptr<Source> program;
  uint32_t program_pid = 0;
  std::vector<std::shared_ptr<Source>> programs;
  // Sound groups: each program with a sound session is captured alone, for its group's track only.
  bool groups = false;                              // set by open(), before poll() runs
  Settings group_settings;                          // the same: what the game rules are built from
  std::vector<std::shared_ptr<Source>> group_srcs;  // the ones made and not yet dropped; in `late` as well
  std::vector<LiveSource> group_tried;              // as tried_hist
  std::atomic<uint32_t> game_pid{0};                // set_game
  std::atomic<bool> group_logged{false};            // one failure is logged, not one per program
  HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);  // poll() looks again now
  struct KnownProgram {
    uint32_t pid;
    uint64_t created;
    std::optional<SoundGroup> group;
  };
  std::wstring group_ini;           // watch_game_lists, set before open()
  // poll()'s own: the group of each program with a session, what recognises a game, and since when.
  std::vector<KnownProgram> known;
  GameRules rules;
  ULONGLONG rules_built = 0;
  FILETIME ini_written{};
  std::thread poll_thread;
  HANDLE poll_exited = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::atomic<bool> app_wanted{false};  // APPLICATION SOUND with programs chosen
  std::atomic<bool> app_found{false};   // at least one chosen program was running at some point

  ~Impl() {
    CloseHandle(stop_event);
    CloseHandle(poll_exited);
    CloseHandle(wake);
  }

  // Compares the chosen programs with the running sources: opens what is missing, stops a source that a parent
  // process's source covers or whose process is gone. `is_late`: while recording.
  void refresh_apps(bool is_late);
  // The same for the sound groups. True: a program waits for a free slot, look again soon.
  bool refresh_groups(SessionWatch& watch);
  void build_rules();
  void refresh_rules();  // after a change of the lists in Settings
  void poll();
  // Under app_mu. Joins and drops the sources of `srcs` that ended, and remembers in `hist` the processes whose source
  // ended on its own; then what runs, and what must not be opened again.
  void settle(std::vector<std::shared_ptr<Source>>& srcs, std::vector<LiveSource>& hist, std::vector<LiveSource>& live,
              std::vector<LiveSource>& tried);
  void retire(const std::vector<std::shared_ptr<Source>>& srcs, uint32_t pid);  // under app_mu
  void start_late(const std::shared_ptr<Source>& src);                          // under app_mu

  HRESULT open(Source& src, HANDLE packet, ComPtr<IAudioClient>& client, ComPtr<IAudioCaptureClient>& capture);
  HRESULT pump(Source& src, HANDLE packet, IAudioCaptureClient* capture, Denoiser clean);
  void run(Source& src);
};

void AudioCapture::Impl::settle(std::vector<std::shared_ptr<Source>>& srcs, std::vector<LiveSource>& hist,
                                std::vector<LiveSource>& live, std::vector<LiveSource>& tried) {
  // Joined and dropped, so a program that keeps restarting does not pile up threads and handles.
  for (auto it = srcs.begin(); it != srcs.end();) {
    const std::shared_ptr<Source> s = *it;
    if (!s->finished) {
      ++it;
      continue;
    }
    if (s->thread.joinable()) s->thread.join();  // finished is its last act
    if (!s->retired) hist.push_back({s->pid, s->created});
    late.erase(std::remove(late.begin(), late.end(), s), late.end());
    it = srcs.erase(it);
  }
  tried = hist;
  for (const auto& s : srcs) {
    if (s->retired) continue;
    if (s->state == Source::State::Abandoned) {
      tried.push_back({s->pid, s->created});  // given up on: not opened again
    } else {
      live.push_back({s->pid, s->created, s->state == Source::State::Ready && SUCCEEDED(s->hr.load())});
    }
  }
}

void AudioCapture::Impl::retire(const std::vector<std::shared_ptr<Source>>& srcs, uint32_t pid) {
  for (const auto& s : srcs)
    if (s->pid == pid && !s->retired && !s->finished) {
      s->retired = true;
      SetEvent(s->stop_ev);
    }
}

void AudioCapture::Impl::start_late(const std::shared_ptr<Source>& src) {
  src->late = true;
  src->deadline = GetTickCount64() + kOpenDeadlineMs;
  late.push_back(src);
  src->thread = std::thread([self = shared_from_this(), src] { self->run(*src); });
}

void AudioCapture::Impl::refresh_apps(bool is_late) {
  bool named = false;  // a program chosen by name needs the sessions that play sound to pick among its processes
  for (const std::wstring& e : app_entries) named = named || e != kRecordedWindowApp;
  const std::vector<ProcessEntry> procs = running_processes();  // slow calls first, outside the lock
  const std::vector<uint32_t> playing = named ? playing_pids() : std::vector<uint32_t>{};
  std::lock_guard lock(app_mu);
  if (app_stopping) return;
  if (procs.empty()) return;  // the snapshot failed: skip the round, never retire on a bad one
  std::vector<LiveSource> live, tried;
  settle(app_srcs, tried_hist, live, tried);
  const AppPlan plan = plan_app_sources(app_entries, window_pid, procs, playing, live, tried);
  if (plan.found) app_found = true;
  for (uint32_t pid : plan.retire) retire(app_srcs, pid);
  for (const AppPick& pick : plan.open) {
    if (pick.entry >= kMaxAppExes) continue;
    // Any free app slot: a program may have several sources (two instances), all on its entry's track.
    int slot = -1;
    for (int cand = kAppSlot0; cand < kGroupSlot0 && slot < 0; ++cand)
      if (std::none_of(app_srcs.begin(), app_srcs.end(), [&](const auto& s) { return s->slot == cand && !s->finished; }))
        slot = cand;
    if (slot < 0) continue;  // every slot is taken: the next round
    mixer.set_stem_key(slot, kAppSlot0 + int(pick.entry));  // the entry's track
    auto src = std::make_shared<Source>();
    src->kind = AudioSource::App;
    src->slot = slot;
    src->pid = pick.pid;
    for (const ProcessEntry& p : procs)
      if (p.pid == pick.pid) src->created = p.created;
    app_srcs.push_back(src);
    if (is_late)
      start_late(src);
    else
      sources.push_back(std::move(src));  // started by open() with the others
  }
}

void AudioCapture::Impl::build_rules() {
  rules = build_game_rules(group_settings);
  rules_built = GetTickCount64();
}

void AudioCapture::Impl::refresh_rules() {
  WIN32_FILE_ATTRIBUTE_DATA file{};
  if (group_ini.empty() || !GetFileAttributesExW(group_ini.c_str(), GetFileExInfoStandard, &file) ||
      CompareFileTime(&file.ftLastWriteTime, &ini_written) == 0)
    return;
  ini_written = file.ftLastWriteTime;
  if (!refresh_game_lists(group_ini, group_settings)) return;
  build_rules();
  known.clear();  // sorted again
}

bool AudioCapture::Impl::refresh_groups(SessionWatch& watch) {
  // Slow calls first, outside the lock; the processes after the sessions, so that every session's process is listed.
  const std::optional<std::vector<uint32_t>> pids = watch.pids();
  if (!pids) return false;
  const std::vector<ProcessEntry> procs = running_processes();
  if (procs.empty()) return false;
  std::vector<SoundProgram> playing;
  std::vector<KnownProgram> seen;
  const auto group_of = [&](const ProcessEntry& p) {
    const std::wstring path = exe_path_of(p.pid);
    auto group = sound_group(rules, path, p.exe);
    // It may be a game installed since the library folders were read.
    if (group == SoundGroup::Other && rules_rebuild_due(GetTickCount64(), rules_built)) {
      build_rules();
      group = sound_group(rules, path, p.exe);
    }
    return group;
  };
  for (const uint32_t pid : *pids) {
    const ProcessEntry* p = find_process(procs, pid);
    if (!p || std::any_of(seen.begin(), seen.end(), [&](const KnownProgram& k) { return k.pid == pid; })) continue;
    const auto k = std::find_if(known.begin(), known.end(),
                                [&](const KnownProgram& o) { return o.pid == pid && o.created == p->created; });
    seen.push_back(k != known.end() ? *k : KnownProgram{pid, p->created, group_of(*p)});
    if (seen.back().group) playing.push_back({pid, *seen.back().group});
  }
  known = std::move(seen);

  std::lock_guard lock(app_mu);
  if (app_stopping) return false;
  std::vector<LiveSource> live, tried;
  settle(group_srcs, group_tried, live, tried);
  const GroupPlan plan = plan_group_sources(playing, game_pid, procs, live, tried);
  for (const uint32_t pid : plan.retire) retire(group_srcs, pid);
  for (const SoundProgram& p : plan.keep)  // a program may have become the game, or stopped being it
    for (const auto& s : group_srcs)
      if (s->pid == p.pid && !s->retired) mixer.set_stem_key(s->slot, kGroupKey0 + int(p.group));
  for (const SoundProgram& p : plan.open) {
    // A slot whose source is gone and whose sound has all been written: a new key would move what is left of it.
    int slot = -1;
    for (int cand = kGroupSlot0; cand < kGroupSlot0 + kMaxGroupSources && slot < 0; ++cand)
      if (mixer.slot_empty(cand) &&
          std::none_of(group_srcs.begin(), group_srcs.end(), [&](const auto& s) { return s->slot == cand; }))
        slot = cand;
    if (slot < 0) return true;
    mixer.set_stem_key(slot, kGroupKey0 + int(p.group));
    auto src = std::make_shared<Source>();
    src->kind = AudioSource::App;
    src->slot = slot;
    src->pid = p.pid;
    src->created = find_process(procs, p.pid)->created;
    src->quiet = true;
    group_srcs.push_back(src);
    start_late(src);
  }
  return false;
}

void AudioCapture::Impl::poll() {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    std::optional<SessionWatch> watch;  // gone before COM is
    if (groups) {
      watch.emplace(wake);
      build_rules();  // here, so that opening never waits for the disk
    }
    const HANDLE waits[] = {stop_event, wake};  // stop() wakes it at once
    DWORD wait = groups ? 0 : kLatePollMs;      // the groups have not been looked for yet
    for (;;) {
      const DWORD r = WaitForMultipleObjects(2, waits, FALSE, wait);
      if (r != WAIT_TIMEOUT && r != WAIT_OBJECT_0 + 1) break;
      wait = kLatePollMs;
      if (app_polling) refresh_apps(true);
      // After a new session once more soon: it can be reported before it is listed.
      if (watch) refresh_rules();
      if (watch && (refresh_groups(*watch) || r == WAIT_OBJECT_0 + 1)) wait = kSoonMs;
      std::lock_guard lock(app_mu);
      const ULONGLONG now = GetTickCount64();
      for (auto& src : late)
        if (src->state == Source::State::Opening && now > src->deadline &&
            src->leave_opening(Source::State::Abandoned) && !src->quiet)  // given up on: never pumps
          warnings |= audio_open_warning(AudioSource::App, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
  }
  if (SUCCEEDED(co)) CoUninitialize();
  SetEvent(poll_exited);
}

HRESULT AudioCapture::Impl::open(Source& src, HANDLE packet, ComPtr<IAudioClient>& client,
                                 ComPtr<IAudioCaptureClient>& capture) {
  HRESULT hr;
  DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
  const ProgramActivation program_open = program_activation(src.include_pid, exclude_pid);
  if (src.kind == AudioSource::App) {
    if (FAILED(hr = activate_process_loopback(src.pid, false, client))) return hr;
    flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;  // our fixed format, no conversion flags
  } else if (src.kind == AudioSource::System && program_open.kind == ProgramLoopback::Include) {
    // An AUTO replay's game phase: the game's process tree alone. Never the endpoint instead (that would put every
    // program in the game's clip): when this cannot be opened the slot stays silent until the next switch.
    if (FAILED(hr = activate_process_loopback(program_open.pid, false, client))) return hr;
    flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
  } else if (src.kind == AudioSource::System && program_open.kind == ProgramLoopback::Exclude &&
             SUCCEEDED(activate_process_loopback(program_open.pid, true, client))) {
    // All system sound except javil's own (a desktop replay's own sounds stay out of its clips), following the
    // default device as it changes. Where this is not available the plain endpoint loopback below is used.
    flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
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
HRESULT AudioCapture::Impl::pump(Source& src, HANDLE packet, IAudioCaptureClient* capture, Denoiser clean) {
  // NOISE SUPPRESSION: packets go through the filter, which gives them back a little later but at their own place on
  // the timeline (the encoder stays kAudioLagFrames behind, far more than that). What it still holds comes out on every
  // way out of here.
  struct MicFilter {
    std::optional<DenoiseFramer> framer;
    DenoiseSink put;
    ~MicFilter() {
      if (framer) framer->flush(put);
    }
  } filter;
  if (clean) {
    filter.put = [&](int64_t to, const float* stereo, size_t n) { mixer.push(src.slot, to, stereo, n); };
    filter.framer.emplace(std::move(clean));
  }
  std::vector<float> zeros;
  int64_t expected = -1;  // where the previous packet ended
  int packets = 0;        // pushed so far
  const HANDLE waits[] = {stop_event, src.stop_ev, packet};
  for (;;) {
    if (WaitForMultipleObjects(3, waits, FALSE, INFINITE) != WAIT_OBJECT_0 + 2) return S_OK;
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
      // A source that joins while recording starts with a short first packet: its first packets go where their
      // timestamps say, since following the drift one frame a packet from there would bend the pitch for seconds.
      const int64_t at = place_packet(stamped, src.late && packets < kSettlePackets ? -1 : expected, (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0);
      const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
      if (filter.framer) {
        filter.framer->push(at, silent ? nullptr : reinterpret_cast<const float*>(data), frames, filter.put);
      } else if (silent) {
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
    // After the microphone started and before wait_open() goes on: what it hears meanwhile waits in its 1 s buffer.
    Denoiser clean;
    if (SUCCEEDED(hr) && src.kind == AudioSource::Mic && denoise) {
      clean = load_mic_denoiser();
      if (!clean) log_failure(L"sound: no noise filter, the microphone is recorded as it is");
    }
    src.hr = hr;
    const bool kept = src.leave_opening(Impl::Source::State::Ready);  // false: given up on, so never pump
    SetEvent(src.settled);
    // wait_open() does not see a late source. A quiet one is never a warning: a slot of set_program is silent until the
    // next switch, and a program of a sound group is still in the mix.
    if (FAILED(hr) && kept && src.late && !src.retired && process_alive(src.pid)) {
      if (!src.quiet) warnings |= audio_open_warning(src.kind, hr);
      if (src.quiet && src.kind == AudioSource::App && !group_logged.exchange(true)) {
        wchar_t msg[96];
        swprintf_s(msg, L"sound: a program could not be put on its own track, hr=0x%08lX",
                   static_cast<unsigned long>(hr));
        log_failure(msg);
      }
    }
    if (SUCCEEDED(hr) && kept) {
      if (src.fell_back) warnings |= MicFallback;  // only once the default actually runs
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
      // e.g. the device was unplugged; a program that quit is no failure, nor a game whose sound set_program took
      if (FAILED(pump(src, packet, capture.Get(), std::move(clean))) && !src.quiet &&
          !(src.kind == AudioSource::App && !process_alive(src.pid)))
        warnings |= AudioFailed;
    }
    if (client) client->Stop();
  }
  if (packet) CloseHandle(packet);
  if (SUCCEEDED(co)) CoUninitialize();
  src.finished = true;
}

AudioCapture::AudioCapture() : impl_(std::make_shared<Impl>()) {}

AudioCapture::~AudioCapture() { stop(); }

void AudioCapture::open(const Settings& settings, const CaptureTarget& target, int64_t qpc_start,
                        uint32_t exclude_pid) {
  Impl& s = *impl_;
  s.exclude_pid = exclude_pid;
  LARGE_INTEGER f{};
  QueryPerformanceFrequency(&f);
  s.qpc_freq = f.QuadPart;
  s.qpc_start = qpc_start;
  s.start_100ns = qpc_to_100ns(qpc_start, s.qpc_freq);
  s.mic_device = settings.mic_device;
  s.denoise = settings.noise_suppression;

  auto add = [&s](AudioSource kind, int slot, uint32_t pid) {
    auto src = std::make_shared<Impl::Source>();
    src->kind = kind;
    src->slot = slot;
    src->pid = pid;
    s.sources.push_back(std::move(src));
  };
  if (settings.mic) add(AudioSource::Mic, kMicSlot, 0);
  if (settings.system_sound) {
    add(AudioSource::System, kSystemSlot, 0);
    std::lock_guard lock(s.app_mu);
    s.program = s.sources.back();
  }
  if (settings.app_sound) {
    s.app_entries = clean_app_exes(settings.app_exes);
    s.window_pid = target.pid;
    s.app_wanted = !s.app_entries.empty();
    if (s.app_wanted) s.refresh_apps(false);
  }

  if (uses_sound_groups(settings)) {
    s.groups = true;
    s.group_settings = settings;
    for (int i = 0; i < kMaxGroupSources; ++i) s.mixer.set_in_mix(kGroupSlot0 + i, false);
  }

  // All sources open in parallel. Each thread shares ownership of everything it touches, so one stuck in the audio
  // stack can be left behind (detached) without blocking stop() or touching freed memory.
  s.open_deadline = GetTickCount64() + kOpenDeadlineMs;
  for (auto& src : s.sources) src->thread = std::thread([self = impl_, src] { self->run(*src); });
  // The chosen programs are looked for again every few seconds while recording: one that was not running at the
  // start, one that started again after it ended, a parent process that covers a source already running. Entries
  // that can only be the recorded window's process are settled at the start: nothing to wait for.
  for (const std::wstring& e : s.app_entries)
    if (e != kRecordedWindowApp) s.app_polling = true;
  if (s.app_polling || s.groups) s.poll_thread = std::thread([self = impl_] { self->poll(); });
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
      log_failure(std::wstring(L"sound: ") + (msg + 7));  // recorded on without that source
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
    all.insert(all.end(), s.programs.begin(), s.programs.end());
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

void AudioCapture::set_program(uint32_t include_pid) {
  Impl& s = *impl_;
  // Under app_mu throughout: stop() either sees the new source in `programs` (and joins or leaves it behind) or this
  // sees app_stopping and adds none. Nothing here waits on the audio stack: the old source is only told to stop, and
  // the new one opens on its own thread.
  std::lock_guard lock(s.app_mu);
  if (s.app_stopping || !s.program || include_pid == s.program_pid) return;
  // Retired sources that have ended are joined and dropped (finished is a thread's last act, so this never waits);
  // one still stuck opening stays for stop(), and never pumps: its stop_ev is set.
  for (auto it = s.programs.begin(); it != s.programs.end();) {
    if ((*it)->retired && (*it)->finished) {
      if ((*it)->thread.joinable()) (*it)->thread.join();
      it = s.programs.erase(it);
    } else {
      ++it;
    }
  }
  s.program->retired = true;
  SetEvent(s.program->stop_ev);
  // The same slot and stem key, so the tracks never change. It joins as a late source: its first packets go where
  // their timestamps say, and the mixer's silence fills the moment between the two.
  auto src = std::make_shared<Impl::Source>();
  src->kind = AudioSource::System;
  src->slot = kSystemSlot;
  src->include_pid = include_pid;
  src->late = true;
  src->quiet = true;
  s.program = src;
  s.program_pid = include_pid;
  s.programs.push_back(src);
  src->thread = std::thread([self = impl_, src] { self->run(*src); });
}

void AudioCapture::watch_game_lists(const std::wstring& ini) { impl_->group_ini = ini; }

void AudioCapture::set_game(uint32_t pid) {
  impl_->game_pid = pid;
  SetEvent(impl_->wake);
}

uint32_t AudioCapture::warnings() const {
  // Only when none of the chosen programs was running at any time of the recording.
  const bool none = impl_->app_wanted && !impl_->app_found;
  return impl_->warnings | (none ? uint32_t(AppNotRunning) : 0u);
}
AudioMixer& AudioCapture::mixer() { return impl_->mixer; }

}  // namespace javil
