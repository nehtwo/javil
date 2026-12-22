#include "settings_app/mic_test.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>

#include "core/mic_meter.h"
#include "media/audio_devices.h"

using Microsoft::WRL::ComPtr;

namespace javil {

struct MicTest::Impl {
  HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::atomic<float> peak{0.0f};
  std::atomic<bool> quiet{false};  // stop() gave up waiting: post nothing more
  HWND hwnd = nullptr;
  UINT msg = 0;
  LPARAM tag = 0;
  std::wstring device_id;
  std::mutex sample_mu;  // guards the next two
  size_t keep_frames = 0;
  std::vector<float> sample;  // at most keep_frames stereo frames, in memory only

  ~Impl() {
    if (stop_event) CloseHandle(stop_event);
  }
  void post(HRESULT hr) {
    if (!quiet) PostMessageW(hwnd, msg, WPARAM(hr), tag);
  }
  void keep_peak(float p) {
    float cur = peak.load();
    while (p > cur && !peak.compare_exchange_weak(cur, p)) {
    }
  }
  void keep_sample(const float* stereo, size_t frames) {  // null: silence
    std::lock_guard lock(sample_mu);
    const size_t n = std::min(frames, keep_frames - std::min(keep_frames, sample.size() / 2)) * 2;
    if (stereo)
      sample.insert(sample.end(), stereo, stereo + n);
    else
      sample.insert(sample.end(), n, 0.0f);
  }
  HRESULT open(HANDLE packet, ComPtr<IAudioClient>& client, ComPtr<IAudioCaptureClient>& capture);
  void run();
};

HRESULT MicTest::Impl::open(HANDLE packet, ComPtr<IAudioClient>& client, ComPtr<IAudioCaptureClient>& capture) {
  HRESULT hr;
  ComPtr<IMMDevice> device;
  // A chosen mic that is gone falls back to the default, as a recording would.
  if (FAILED(hr = open_capture_device(device_id, &device, nullptr))) return hr;
  if (FAILED(hr = device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                   reinterpret_cast<void**>(client.GetAddressOf()))))
    return hr;
  WAVEFORMATEX f{};  // the recorder's format: 48 kHz float stereo, converted by Windows
  f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
  f.nChannels = 2;
  f.nSamplesPerSec = 48000;
  f.wBitsPerSample = 32;
  f.nBlockAlign = 8;
  f.nAvgBytesPerSec = 48000 * 8;
  const DWORD flags =
      AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
  if (FAILED(hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2'000'000, 0, &f, nullptr))) return hr;  // 200 ms
  if (FAILED(hr = client->SetEventHandle(packet))) return hr;
  if (FAILED(hr = client->GetService(IID_PPV_ARGS(&capture)))) return hr;
  return client->Start();
}

void MicTest::Impl::run() {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const HANDLE packet = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    HRESULT hr = packet ? open(packet, client, capture) : HRESULT_FROM_WIN32(GetLastError());
    post(hr);
    const HANDLE waits[] = {stop_event, packet};
    while (SUCCEEDED(hr) && WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
      for (;;) {
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD bf = 0;
        hr = capture->GetBuffer(&data, &frames, &bf, nullptr, nullptr);
        if (hr == AUDCLNT_S_BUFFER_EMPTY) {
          hr = S_OK;
          break;
        }
        if (FAILED(hr)) {
          post(hr);  // e.g. the microphone was unplugged
          break;
        }
        const float* heard = bf & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<const float*>(data);
        if (heard) keep_peak(peak_of(heard, size_t(frames) * 2));
        keep_sample(heard, frames);
        capture->ReleaseBuffer(frames);
      }
    }
    if (client) client->Stop();
  }
  if (packet) CloseHandle(packet);
  if (SUCCEEDED(co)) CoUninitialize();
}

MicTest::MicTest() = default;

MicTest::~MicTest() { stop(); }

void MicTest::start(HWND hwnd, UINT msg, LPARAM tag, const std::wstring& device_id, size_t keep_frames) {
  stop();
  impl_ = std::make_shared<Impl>();
  impl_->hwnd = hwnd;
  impl_->msg = msg;
  impl_->tag = tag;
  impl_->device_id = device_id;
  impl_->keep_frames = keep_frames;
  auto* keep = new std::shared_ptr<Impl>(impl_);  // the thread's own reference, released when it ends
  thread_ = CreateThread(
      nullptr, 0,
      [](void* p) -> DWORD {
        std::shared_ptr<Impl> self = std::move(*static_cast<std::shared_ptr<Impl>*>(p));
        delete static_cast<std::shared_ptr<Impl>*>(p);
        self->run();
        return 0;
      },
      keep, 0, nullptr);
  if (!thread_) {
    delete keep;
    PostMessageW(hwnd, msg, WPARAM(HRESULT_FROM_WIN32(GetLastError())), tag);
    impl_.reset();
  }
}

void MicTest::stop() {
  if (!impl_) return;
  SetEvent(impl_->stop_event);
  if (thread_) {
    if (WaitForSingleObject(thread_, 2000) != WAIT_OBJECT_0) impl_->quiet = true;
    CloseHandle(thread_);
    thread_ = nullptr;
  }
  impl_.reset();
}

std::vector<float> MicTest::take_sample() {
  if (!impl_) return {};
  std::lock_guard lock(impl_->sample_mu);
  impl_->keep_frames = 0;
  return std::exchange(impl_->sample, {});
}

float MicTest::take_peak() { return impl_ ? impl_->peak.exchange(0.0f) : 0.0f; }

}  // namespace javil
