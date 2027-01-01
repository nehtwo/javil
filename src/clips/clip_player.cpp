#include "clips/clip_player.h"

#include <audioclient.h>
#include <mferror.h>
#include <mmdeviceapi.h>
#include <timeapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <utility>
#include <thread>

#include "core/clip_play.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

constexpr size_t kAhead = 4;                         // pictures read before they are due
constexpr REFERENCE_TIME kSpeakerBuffer = 400'000;  // 40 ms: a tick is heard no later than that
constexpr int64_t kMs = kHns / 1000;

int64_t now_hns() {
  static const int64_t per_second = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return int64_t(f.QuadPart);
  }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart / per_second * kHns + t.QuadPart % per_second * kHns / per_second;
}
int64_t frames_of(int64_t hns) { return (hns * kClipRate + kHns / 2) / kHns; }
int64_t hns_of(int64_t frames) { return frames * kHns / kClipRate; }

// Waits end on time while something plays.
struct FineTimer {
  FineTimer() { timeBeginPeriod(1); }
  ~FineTimer() { timeEndPeriod(1); }
  FineTimer(const FineTimer&) = delete;
  FineTimer& operator=(const FineTimer&) = delete;
};

// Picture buffers, used again: a new one for each picture costs more than filling it.
class Pool : public std::enable_shared_from_this<Pool> {
 public:
  std::shared_ptr<ClipFrame> take() {
    std::unique_ptr<ClipFrame> f;
    {
      std::lock_guard lock(mu_);
      if (!free_.empty()) f = std::move(free_.back()), free_.pop_back();
    }
    if (!f) f = std::make_unique<ClipFrame>();
    return {f.release(), [pool = shared_from_this()](ClipFrame* p) { pool->give(p); }};
  }

 private:
  void give(ClipFrame* p) {
    std::unique_ptr<ClipFrame> f(p);
    std::lock_guard lock(mu_);
    if (free_.size() < kAhead + 2) free_.push_back(std::move(f));
  }
  std::mutex mu_;
  std::vector<std::unique_ptr<ClipFrame>> free_;
};

// The default speaker, playing float stereo at kClipRate in shared mode.
class Speaker {
 public:
  HRESULT open(bool mute) {
    close();
    ComPtr<IMMDevice> device;
    HRESULT hr = S_OK;
    if (!all_) hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all_));
    if (FAILED(hr)) return hr;
    if (FAILED(hr = all_->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) return hr;
    id_ = id_of(device.Get());
    if (FAILED(hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client_))) return hr;
    WAVEFORMATEX f{WAVE_FORMAT_IEEE_FLOAT, 2, kClipRate, kClipRate * 8, 8, 32, 0};
    hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED,
                             AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                 AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                             kSpeakerBuffer, 0, &f, nullptr);
    if (SUCCEEDED(hr)) hr = client_->SetEventHandle(ready);
    if (SUCCEEDED(hr)) hr = client_->GetBufferSize(&size_);
    if (SUCCEEDED(hr)) hr = client_->GetService(IID_PPV_ARGS(&render_));
    if (SUCCEEDED(hr)) hr = client_->GetService(IID_PPV_ARGS(&clock_));
    if (SUCCEEDED(hr)) hr = clock_->GetFrequency(&rate_);
    if (SUCCEEDED(hr) && mute) {
      ComPtr<IAudioStreamVolume> volume;
      hr = client_->GetService(IID_PPV_ARGS(&volume));
      if (SUCCEEDED(hr)) hr = volume->SetChannelVolume(0, 0.0f);
      if (SUCCEEDED(hr)) hr = volume->SetChannelVolume(1, 0.0f);
    }
    if (FAILED(hr)) close();
    return hr;
  }
  void close() {
    clock_.Reset();
    render_.Reset();
    client_.Reset();
  }
  bool is_open() const { return client_ != nullptr; }
  // Another speaker is the default one now.
  bool moved() const {
    ComPtr<IMMDevice> device;
    if (!all_ || FAILED(all_->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) return false;
    const std::wstring id = id_of(device.Get());
    return !id.empty() && id != id_;
  }
  HRESULT start() { return client_->Start(); }
  void stop() {
    if (!client_) return;
    client_->Stop();
    client_->Reset();  // the clock counts from 0 again
  }
  HRESULT room(UINT32& frames) {
    UINT32 waiting = 0;
    const HRESULT hr = client_->GetCurrentPadding(&waiting);
    frames = SUCCEEDED(hr) ? size_ - waiting : 0;
    return hr;
  }
  HRESULT put(const float* p, UINT32 frames) {
    BYTE* to = nullptr;
    const HRESULT hr = render_->GetBuffer(frames, &to);
    if (FAILED(hr)) return hr;
    memcpy(to, p, size_t(frames) * 8);
    return render_->ReleaseBuffer(frames, 0);
  }
  // What has been heard since start(), at the time `at`.
  HRESULT heard(int64_t& hns, int64_t& at) {
    UINT64 pos = 0, qpc = 0;
    const HRESULT hr = clock_->GetPosition(&pos, &qpc);
    hns = int64_t(double(pos) / double(rate_) * double(kHns));
    at = int64_t(qpc);
    return hr;
  }

  const HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  Speaker() = default;
  Speaker(const Speaker&) = delete;
  Speaker& operator=(const Speaker&) = delete;
  ~Speaker() {
    close();
    CloseHandle(ready);
  }

 private:
  static std::wstring id_of(IMMDevice* device) {
    wchar_t* p = nullptr;
    if (FAILED(device->GetId(&p))) return {};
    const std::wstring id = p;
    CoTaskMemFree(p);
    return id;
  }
  ComPtr<IMMDeviceEnumerator> all_;
  std::wstring id_;
  ComPtr<IAudioClient> client_;
  ComPtr<IAudioRenderClient> render_;
  ComPtr<IAudioClock> clock_;
  UINT32 size_ = 0;
  UINT64 rate_ = 1;
};

// The clip's sound tracks from one place on, each as an unbroken run of frames.
class Tracks {
 public:
  explicit Tracks(ClipSource& s) : source_(s), runs_(s.sounds()) {}

  HRESULT start(int64_t at_hns) {
    next_ = frames_of(at_hns);
    for (Run& r : runs_) r = {};
    return source_.seek(at_hns);
  }
  int64_t at() const { return next_; }
  // `frames` more of every track, silent where it has nothing. The pointers hold until the next call.
  HRESULT take(size_t frames, std::vector<const float*>& out) {
    out.clear();
    for (size_t k = 0; k < runs_.size(); ++k) {
      Run& r = runs_[k];
      r.sound.erase(r.sound.begin(), r.sound.begin() + ptrdiff_t(std::min(r.used, r.sound.size())));
      r.used = frames * 2;
      while (!r.ended && r.sound.size() < frames * 2) {
        piece_.clear();
        int64_t t = 0;
        const HRESULT hr = source_.next_sound(k, piece_, t);
        if (FAILED(hr)) return hr;
        if (hr == S_FALSE) {
          r.ended = true;
          break;
        }
        // Pieces follow each other; only the first one's place, or a real gap, counts.
        const int64_t have = next_ + int64_t(r.sound.size() / 2);
        int64_t from = frames_of(t);
        if (r.begun && std::abs(from - r.expected) < kClipRate / 50) from = r.expected;
        r.begun = true;
        r.expected = from + int64_t(piece_.size() / 2);
        if (from > have) r.sound.resize(r.sound.size() + size_t(std::min<int64_t>(from - have, kClipRate * 10)) * 2);
        const size_t skip = size_t(std::clamp<int64_t>(have - from, 0, int64_t(piece_.size() / 2))) * 2;
        r.sound.insert(r.sound.end(), piece_.begin() + ptrdiff_t(skip), piece_.end());
      }
      if (r.sound.size() < frames * 2) r.sound.resize(frames * 2);
    }
    for (const Run& r : runs_) out.push_back(r.sound.data());
    next_ += int64_t(frames);
    return S_OK;
  }

 private:
  struct Run {
    std::vector<float> sound;  // from next_ on, once the `used` samples of the last call are gone
    size_t used = 0;
    int64_t expected = 0;
    bool begun = false, ended = false;
  };
  ClipSource& source_;
  std::vector<Run> runs_;
  std::vector<float> piece_;
  int64_t next_ = 0;  // the next frame to give
};

}  // namespace

struct ClipPlayer::Card {
  ClipDevice get() {  // again after a reset of the card
    std::lock_guard lock(mu);
    if (!device.d3d || FAILED(device.d3d->GetDeviceRemovedReason())) make_clip_device(device);
    return device;
  }
  std::mutex mu;
  ClipDevice device;
};

struct ClipPlayer::Shared {
  HWND hwnd;
  UINT msg;
  std::shared_ptr<ClipPlayerTest> test;
  std::shared_ptr<Card> card;
  std::wstring path;
  bool sound = false, loop = false;

  std::mutex mu;
  std::condition_variable cv;  // anything below changed
  // Asked for
  bool quit = false, playing = true;
  Size fit{};
  int jump = 1;         // counts up with every new place to play from
  int64_t from = 0;     // hns: that place, and where it stands while nothing plays
  bool back = false;    // it is the picture before that place that is wanted, and the place is then its own
  int next = 0;         // pictures to step on without a new place
  std::vector<bool> on;
  // Reached
  int threads = 2;
  int pictured = 0;     // the jump whose first picture is there
  bool no_picture = false, no_sound = false, failed = false, ended = false;
  int64_t length = 0, frame_length = kHns / 30;
  std::shared_ptr<const ClipFrame> latest;
  // The clock: at `tick` it was at `place`, and it runs while `running` is the current jump.
  int running = 0;
  int64_t place = 0, tick = 0;
  std::atomic<bool> told{false};

  void tell() {
    if (!told.exchange(true)) PostMessageW(hwnd, msg, 0, 0);
  }
  // All of these with `mu` held.
  bool runs() const { return running == jump; }
  int64_t clock() const {
    if (!runs()) return from;
    const int64_t t = place + now_hns() - tick;
    return length > 0 ? std::clamp<int64_t>(t, 0, length) : std::max<int64_t>(t, 0);
  }
  void halt() {  // where it is now
    from = clock();
    running = 0;
  }
  void keep_inside() { from = std::min(from, std::max<int64_t>(length - frame_length, 0)); }
  void known(int64_t clip) {
    length = std::max(length, clip);
    if (!runs()) keep_inside();
  }
  void go_to(int64_t hns) {
    running = 0;
    from = std::max<int64_t>(hns, 0);
    if (length > 0) keep_inside();  // else once it is known
    ended = back = false;
    next = 0;
    ++jump;
  }
  void fail() {
    failed = true;
    playing = false;
    halt();
  }

  void pictures();
  void sounds();
  void play_sound(ClipSource& source, Speaker& speaker, std::unique_lock<std::mutex>& lock, ULONGLONG& tried);
  bool moved(const Speaker& s) const { return (test && test->other_speaker.exchange(false)) || s.moved(); }
  void done() {
    {
      std::lock_guard lock(mu);
      --threads;
    }
    cv.notify_all();
  }
};

void ClipPlayer::Shared::pictures() {
  ClipSource source;
  std::unique_lock lock(mu);
  const auto pool = std::make_shared<Pool>();
  std::deque<std::shared_ptr<ClipFrame>> ahead;
  Size opened{};
  int at_jump = 0;         // the jump `ahead` belongs to
  int64_t aim = 0;         // pictures over before it are not wanted
  bool over = false;       // the clip has no more pictures
  bool reached = true;     // the aim: a picture has come from there
  std::shared_ptr<ClipFrame> held;  // on the way to the aim: before it, and there may be a later one
  int64_t passed = -1;              // the same, not copied
  int64_t last = INT64_MAX;         // the last picture of the clip, once met
  int errors = 0;
  ULONGLONG last_shown = 0;

  auto show = [&](std::shared_ptr<ClipFrame> f) {
    if (test && test->shown) test->shown(*f, runs() ? clock() : -1);
    latest = std::move(f);
    last_shown = GetTickCount64();
    tell();
  };
  auto stale = [&] { return GetTickCount64() - last_shown > 100; };
  while (!quit) {
    if (no_picture || failed) {
      cv.wait(lock);
      continue;
    }
    if (!(opened == fit)) {  // the first time, a new size, or after an error
      const Size size = fit;
      const bool first = opened.w == 0 && errors == 0;
      lock.unlock();
      const HRESULT hr = source.open_video(path, card->get(), size);
      lock.lock();
      if (quit) break;
      if (FAILED(hr)) {
        if (first && hr == MF_E_INVALIDSTREAMNUMBER) no_picture = true;
        else fail();
        cv.notify_all();
        tell();
        continue;
      }
      opened = size;
      frame_length = source.frame_length();
      known(source.length());
      at_jump = 0;
    }
    // A newer place cancels the way to an older one, unless the screen has not changed for a while: dragging the bar
    // must show something.
    if (at_jump != jump && (at_jump == 0 || reached || over || !stale())) {
      at_jump = jump;
      ahead.clear();
      over = reached = false;
      held.reset();
      passed = -1;
      // Running already: the pictures are opened again, and catch up with the sound.
      aim = runs() ? clock() : std::min(from, last);
      const int64_t to = aim;
      if (to > 0 || latest) {
        lock.unlock();
        const HRESULT hr = source.seek(to);
        lock.lock();
        if (FAILED(hr)) over = true;
        continue;
      }
    }
    // What is due.
    const bool first = pictured != jump;
    if (first && !ahead.empty()) {
      if (back) from = ahead.front()->at;
      show(std::move(ahead.front()));
      ahead.pop_front();
      pictured = jump;
      cv.notify_all();
      continue;
    }
    if (first && over) {  // past the last picture: the one on screen stays
      pictured = jump;
      cv.notify_all();
      continue;
    }
    if (next > 0 && !ahead.empty()) {
      --next;
      from = ahead.front()->at;
      show(std::move(ahead.front()));
      ahead.pop_front();
      continue;
    }
    int64_t wait = -1;  // until the next picture is due
    if (runs()) {
      const int64_t t = clock();
      while (ahead.size() > 1 && frame_step(ahead[0]->at / kMs, t / kMs, frame_length / kMs) == FrameStep::Drop)
        ahead.pop_front();
      if (!ahead.empty()) {
        wait = ahead.front()->at - t;
        if (wait <= 0) {
          show(std::move(ahead.front()));
          ahead.pop_front();
          continue;
        }
      }
    }
    if (over || ahead.size() >= kAhead) {
      if (wait > 0) cv.wait_for(lock, std::chrono::microseconds(wait / 10 + 1));
      else cv.wait(lock);
      continue;
    }
    // Read one more. Behind the clock, pictures that are over are passed by, but one is shown now and then.
    int64_t want = aim;
    if (runs() && ahead.empty() && GetTickCount64() - last_shown < 200) want = std::max(want, clock());
    const int mine = jump;
    lock.unlock();
    auto f = pool->take();
    int64_t at = -1;
    bool got = false;
    const HRESULT hr = source.next_picture(want, *f, at, got);
    lock.lock();
    if (FAILED(hr)) {
      // The graphics card may have been reset: open the clip again, twice at most.
      if (!latest || ++errors > 2) {
        if (!latest) fail();
        over = true;
        cv.notify_all();
        tell();
      } else {
        opened = {};
      }
      continue;
    }
    if (hr == S_FALSE) over = true;
    auto arrived = [&](std::shared_ptr<ClipFrame> p) {
      reached = true;
      if (mine == jump) ahead.push_back(std::move(p));
      else if (stale()) show(std::move(p));  // while the bar is dragged
    };
    if (!reached && !runs()) {
      // Wanted is the last picture that begins by the aim, however long it stays: pictures can be missing.
      constexpr int64_t kNear = kMs / 10;
      if (!got && !over) {
        passed = std::max(passed, at);
        continue;
      }
      if (over && (held || passed >= 0)) last = held ? held->at : passed;
      if (got && at < aim - kNear) {
        held = std::move(f);
        continue;
      }
      if (over || at > aim + kNear) {
        if (held) {
          arrived(std::move(held));
        } else if (passed >= 0) {  // once more, for the one passed by
          aim = std::exchange(passed, -1);
          over = false;
          lock.unlock();
          const HRESULT again = source.seek(aim);
          lock.lock();
          if (FAILED(again)) over = true;
          continue;
        }
      }
    }
    held.reset();
    if (got) arrived(std::move(f));
  }
}

// Plays from `from` until paused, moved, lost or over. `lock` is held on entry and on return.
void ClipPlayer::Shared::play_sound(ClipSource& source, Speaker& speaker, std::unique_lock<std::mutex>& lock,
                                    ULONGLONG& tried) {
  const int mine = jump;
  // After a lost speaker the clock went on by itself: join it a little ahead.
  const bool joining = runs();
  const int64_t start = joining ? clock() + 50 * kMs : from;
  lock.unlock();
  Tracks tracks(source);
  TrackMixer mixer;
  std::vector<const float*> parts;
  std::vector<float> mixed;
  HRESULT hr = tracks.start(start);
  auto fill = [&]() -> HRESULT {
    UINT32 room = 0;
    HRESULT r = speaker.room(room);
    if (FAILED(r) || room == 0) return r;
    if (test && test->lose_speaker.exchange(false)) return AUDCLNT_E_DEVICE_INVALIDATED;
    std::vector<bool> ticked;
    {
      std::lock_guard l(mu);
      ticked = on;
    }
    const int64_t at = tracks.at();
    if (FAILED(tracks.take(room, parts))) parts.assign(source.sounds(), nullptr);
    mixed.assign(size_t(room) * 2, 0.0f);
    if (parts.empty() || parts[0]) mixer.mix(parts, ticked, room, mixed.data());
    if (test && test->mixed) test->mixed(mixed.data(), room, at);
    return speaker.put(mixed.data(), room);
  };
  if (SUCCEEDED(hr)) hr = fill();
  if (SUCCEEDED(hr) && joining) {
    int64_t left = 0;
    {
      std::lock_guard l(mu);
      left = start - clock();
    }
    if (left > 0) Sleep(DWORD(left / kMs));
  }
  if (SUCCEEDED(hr)) hr = speaker.start();
  bool heard = false, other = false;
  ULONGLONG looked = GetTickCount64();  // at which speaker is the default one
  lock.lock();
  while (SUCCEEDED(hr) && !quit && playing && jump == mine && !ended) {
    lock.unlock();
    const DWORD got = WaitForSingleObject(speaker.ready, 200);
    hr = got == WAIT_OBJECT_0 ? fill() : S_OK;
    int64_t so_far = 0, at = 0;
    if (SUCCEEDED(hr)) hr = speaker.heard(so_far, at);
    if (SUCCEEDED(hr) && GetTickCount64() - looked >= 1000) {
      looked = GetTickCount64();
      if ((other = moved(speaker))) hr = AUDCLNT_E_DEVICE_INVALIDATED;
    }
    lock.lock();
    if (FAILED(hr) || jump != mine || !playing || (heard && !runs())) break;
    if (so_far > 0 || joining) {
      if (so_far > 0) place = start + so_far, tick = at;
      if (!heard && so_far > 0) heard = true, running = mine, cv.notify_all();
      if (clock() >= length) break;
      if (no_picture || !latest || clock() - latest->at > kHns / 5) tell();
    }
  }
  if (FAILED(hr)) tried = other ? 0 : GetTickCount64();  // 0: the other one at once
  lock.unlock();
  speaker.stop();
  if (FAILED(hr)) speaker.close();
  lock.lock();
}

void ClipPlayer::Shared::sounds() {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
  ClipSource source;
  Speaker speaker;
  ULONGLONG tried = 0;  // GetTickCount64 at the last try for a speaker; 0: never
  const HRESULT opened = sound ? source.open_sound(path) : MF_E_INVALIDSTREAMNUMBER;
  std::unique_lock lock(mu);
  no_sound = FAILED(opened);
  if (!no_sound) known(source.length());
  cv.notify_all();
  while (!quit) {
    if (no_picture && no_sound && !failed) {
      fail();
      tell();
    }
    // Starts once the first picture of the place is there, or when there are none.
    if (failed || !playing || ended || (pictured != jump && !no_picture)) {
      cv.wait(lock);
      continue;
    }
    const FineTimer timer;
    const int mine = jump;
    if (!no_sound) {
      if (speaker.is_open()) {
        lock.unlock();
        if (moved(speaker)) speaker.close(), tried = 0;
        lock.lock();
        if (quit || !playing || jump != mine) continue;
      }
      if (!speaker.is_open() && (tried == 0 || GetTickCount64() - tried >= 1000)) {
        tried = GetTickCount64();
        lock.unlock();
        speaker.open(test && test->mute);
        lock.lock();
        if (quit || !playing || jump != mine) continue;
      }
      if (speaker.is_open()) {
        play_sound(source, speaker, lock, tried);
        // Paused and played again before it was noticed: once more, from there.
        if (quit || jump != mine || (playing && !runs() && speaker.is_open())) continue;
      }
    }
    if (playing && clock() < length) {  // no sound, or none just now: the clock alone
      if (!runs()) {
        place = from;
        tick = now_hns();
        running = mine;
        cv.notify_all();
      }
      const int64_t left = std::min<int64_t>(length - clock(), 50 * kMs);
      cv.wait_for(lock, std::chrono::microseconds(left / 10 + 1));
      if (no_picture || !latest || clock() - latest->at > kHns / 5) tell();
      if (jump != mine) continue;
    }
    if (!playing) {
      halt();
    } else if (clock() >= length) {
      if (loop) {
        go_to(0);
      } else {
        halt();
        playing = false;
        ended = true;
      }
      tell();
    }
    cv.notify_all();
  }
}

ClipPlayer::ClipPlayer(HWND hwnd, UINT msg, std::shared_ptr<ClipPlayerTest> test)
    : hwnd_(hwnd), msg_(msg), test_(std::move(test)), card_(std::make_shared<Card>()) {}

ClipPlayer::~ClipPlayer() { close(true); }

void ClipPlayer::open(const std::wstring& path, Size shown, bool sound, bool loop) {
  close(false);
  now_ = std::make_shared<Shared>();
  now_->hwnd = hwnd_;
  now_->msg = msg_;
  now_->test = test_;
  now_->card = card_;
  now_->path = path;
  now_->sound = sound;
  now_->loop = loop;
  now_->fit = {std::max(shown.w, 2), std::max(shown.h, 2)};
  now_->on.assign(64, true);
  for (void (Shared::*work)() : {&Shared::pictures, &Shared::sounds})
    std::thread([s = now_, work] {
      const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      ((*s).*work)();
      if (SUCCEEDED(com)) CoUninitialize();
      s->done();
    }).detach();
}

void ClipPlayer::close(bool wait) {
  if (!now_) return;
  std::unique_lock lock(now_->mu);
  now_->quit = true;
  now_->cv.notify_all();
  if (wait) now_->cv.wait_for(lock, std::chrono::milliseconds(500), [&] { return now_->threads == 0; });
  lock.unlock();
  now_.reset();
}

void ClipPlayer::play(bool on) {
  if (!now_) return;
  std::lock_guard lock(now_->mu);
  if (now_->failed || now_->playing == on) return;
  if (on && now_->ended) now_->go_to(0);
  if (!on) now_->halt();
  now_->playing = on;
  now_->cv.notify_all();
  now_->tell();
}

void ClipPlayer::seek(int64_t ms) {
  if (!now_) return;
  std::lock_guard lock(now_->mu);
  if (now_->failed) return;
  now_->go_to(ms * kMs);
  now_->cv.notify_all();
  now_->tell();
}

void ClipPlayer::step(int frames) {
  if (!now_ || frames == 0) return;
  std::lock_guard lock(now_->mu);
  Shared& s = *now_;
  if (s.failed) return;
  if (s.runs()) s.halt();
  s.playing = false;
  if (s.latest && frames < 0) {
    // Just before the picture on screen; while that one is still on its way, as far again as a picture lasts.
    s.go_to(s.pictured == s.jump ? s.latest->at - kMs + (frames + 1) * s.frame_length
                                 : s.from + frames * s.frame_length);
    s.back = true;
  }
  else if (frames > 0 && !s.ended) s.next += frames;
  s.cv.notify_all();
  s.tell();
}

void ClipPlayer::set_tracks(const std::vector<bool>& on) {
  if (!now_) return;
  std::lock_guard lock(now_->mu);
  now_->on = on;
}

void ClipPlayer::resize(Size shown) {
  if (!now_) return;
  std::lock_guard lock(now_->mu);
  now_->fit = {std::max(shown.w, 2), std::max(shown.h, 2)};
  now_->cv.notify_all();
}

ClipPlayer::State ClipPlayer::state() const {
  if (!now_) return State::Closed;
  std::lock_guard lock(now_->mu);
  const Shared& s = *now_;
  if (s.failed) return State::Failed;
  if (s.ended) return State::Ended;
  if (!s.latest && !s.runs() && s.playing) return State::Opening;
  return s.playing ? State::Playing : State::Paused;
}

int64_t ClipPlayer::position_ms() const {
  if (!now_) return 0;
  std::lock_guard lock(now_->mu);
  return now_->clock() / kMs;
}

std::shared_ptr<const ClipFrame> ClipPlayer::latest() const {
  if (!now_) return nullptr;
  now_->told = false;
  std::lock_guard lock(now_->mu);
  return now_->latest;
}

std::vector<bool> quiet_tracks(const std::wstring& path, const std::atomic<bool>& stop) {
  constexpr float kQuiet = 0.001f;
  ClipSource s;
  if (FAILED(s.open_sound(path))) return {};
  std::vector<bool> quiet(s.sounds(), true), over(s.sounds(), false);
  std::vector<float> piece;
  for (size_t left = s.sounds(); left > 0;)
    for (size_t k = 0; k < quiet.size(); ++k) {  // in turns, so the reader keeps little of the others
      if (stop) return {};
      if (over[k]) continue;
      piece.clear();
      int64_t at = 0;
      const HRESULT hr = s.next_sound(k, piece, at);
      if (FAILED(hr)) return {};
      if (std::any_of(piece.begin(), piece.end(), [](float v) { return std::fabs(v) > kQuiet; })) quiet[k] = false;
      if (hr == S_FALSE || !quiet[k]) {
        // A loud one is read no further: left selected, its samples would pile up.
        over[k] = true;
        --left;
        if (!quiet[k]) s.skip_sound(k);
      }
    }
  return quiet;
}

}  // namespace javil
