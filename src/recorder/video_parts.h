#pragma once
// Internal pieces of VideoSession. Recorder process only.
#include <windows.h>

#include <d3d11_4.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include "core/picker_logic.h"
#include "core/resolution.h"

namespace javil::video {

using Microsoft::WRL::ComPtr;

// One D3D11 device (multithread-protected: WGC, the pacing thread and the encoder all use it) and its WinRT wrapper.
struct Gpu {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice rt_device{nullptr};
};
// On the adapter that drives `monitor` (the default adapter when no adapter claims it).
HRESULT create_gpu(HMONITOR monitor, Gpu& gpu);

// The canvas the capture writes into, and the video processor that turns it into an NV12 frame of the output size.
// Capture threads call copy_*; the pacing thread calls blit. A mutex orders them.
class Compositor {
 public:
  // `canvas` is the target size. Window mode allocates `window_alloc` (at least `canvas`) so a window that grows still
  // fits, and letterboxes the frame's content into the output; other modes stretch the whole canvas over it.
  HRESULT init(const Gpu& gpu, Size canvas, Size out, bool window_mode, Size window_alloc);
  HRESULT make_output_view(ID3D11Texture2D* nv12, ID3D11VideoProcessorOutputView** view);

  // The part of `target` that a monitor at `monitor` shows.
  void copy_from_monitor(ID3D11Texture2D* frame, RectI monitor, RectI target);
  // The window's content (top-left `content` px of the frame).
  void copy_from_window(ID3D11Texture2D* frame, Size content);
  HRESULT blit(ID3D11VideoProcessorOutputView* out);
  // GIF recording: copies what the canvas shows (its top-left content px) into `staging`, a CPU-readable texture
  // made on first use, and reads it into `out` as top-down BGRA. `content` gets its size.
  HRESULT read_back(ComPtr<ID3D11Texture2D>& staging, std::vector<uint32_t>& out, Size& content);

 private:
  std::mutex mu_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<ID3D11VideoContext> vctx_;
  ComPtr<ID3D11VideoDevice> vdev_;
  ComPtr<ID3D11VideoProcessorEnumerator> enum_;
  ComPtr<ID3D11VideoProcessor> vp_;
  ComPtr<ID3D11Texture2D> canvas_;
  ComPtr<ID3D11VideoProcessorInputView> input_;
  Size alloc_{0, 0};
  Size content_{0, 0};
  Size out_{0, 0};
  bool window_mode_ = false;
};

// Windows.Graphics.Capture sessions: one per monitor the target touches, or one for the window.
class Capture {
 public:
  Capture();
  ~Capture();
  // Creates the capture items (no capture yet).
  HRESULT open(const CaptureTarget& target, const std::vector<MonitorInfo>& monitors);
  // Window mode: the window's size when the recording starts (the item's size). Valid after open().
  Size window_size() const;
  // Starts the sessions. `on_closed` gets WindowClosed or MonitorLost, on the thread that called open() (the items'
  // Closed events arrive there, so it must pump messages), while the capture's mutex is held: keep it short and
  // lock-free. `fps` caps the update rate.
  HRESULT start(const Gpu& gpu, Compositor& compositor, std::function<void(uint32_t)> on_closed, int fps);
  // Waits until every session has delivered a frame, or `ms` elapse.
  bool wait_first_frames(DWORD ms);
  void stop();

 private:
  struct Shared;
  std::shared_ptr<Shared> shared_;
};

// The MP4 sink writer with its H.264 stream and a pool of NV12 frames.
class Encoder {
 public:
  Encoder();
  ~Encoder();
  // Opens `path` for `want`. Without `allow_hardware` (Settings' CPU encoder) only the software encoder is tried.
  // When a hardware encoder refuses a choice with a capability error
  // (is_encoder_capability_error), the same choice is retried at align16_down of its size, then the choice steps
  // down (next_step_down from `src`); any other hardware failure goes straight to the software encoder at `want`,
  // which steps down on any failure. `stepped` is set when the result is a step down from `want` (an aligned `want`
  // is not one). With `audio`, every
  // writer also gets an AAC stream (48 kHz stereo, 192 kbps, fed 16-bit PCM). If the writer refuses that stream, the
  // same choice is opened again without it and audio stays off (audio_refused()). The first time BeginWriting fails
  // with audio on, the same choice is also tried once without audio: if that works, audio was the cause
  // (audio_refused()); if not, stepping down goes on with audio.
  HRESULT open(const Gpu& gpu, const std::wstring& path, Size src, EncodeChoice want, bool audio,
               bool allow_hardware, bool& stepped);
  EncodeChoice choice() const { return choice_; }
  bool hardware() const { return hardware_; }  // the open writer uses a hardware encoder
  IMFSinkWriter* writer() const { return writer_.Get(); }
  DWORD audio_stream() const { return audio_stream_; }  // (DWORD)-1 without audio
  bool audio_refused() const { return audio_refused_; }
  // NV12 frames: the pool starts at kMinFrames and grows to kMaxFrames while the encoder holds on to more.
  static constexpr size_t kMinFrames = 3;
  static constexpr size_t kMaxFrames = 8;
  // Renders the canvas into a free NV12 frame and writes it at tick `tick`. S_FALSE: every frame was still held by
  // the encoder after waiting up to `wait_ms`, so the tick was skipped.
  HRESULT write(Compositor& compositor, int64_t tick, DWORD wait_ms);
  // Writes interleaved stereo float frames starting at timeline frame `first_frame` (kMixRate) to the audio stream,
  // as 16-bit PCM. Call from one thread at a time (the pacing thread, then stop() after joining it).
  HRESULT write_audio(int64_t first_frame, const std::vector<float>& stereo);
  HRESULT finalize();
  // Releases the writer without finalizing.
  void abandon();

  struct Slot;

 private:
  // Which step refused a writer.
  enum class Refused { Nothing, Video, AudioStream, BeginWriting };
  HRESULT try_open(const std::wstring& path, EncodeChoice c, bool hardware, bool audio, Refused& refused);
  HRESULT add_slot(Compositor& compositor);

  ComPtr<ID3D11Device> device_;
  ComPtr<IMFDXGIDeviceManager> manager_;
  UINT reset_token_ = 0;
  ComPtr<IMFSinkWriter> writer_;
  DWORD stream_ = 0;
  DWORD audio_stream_ = DWORD(-1);
  bool audio_refused_ = false;
  bool hardware_ = false;
  std::vector<int16_t> pcm_;  // write_audio's scratch
  EncodeChoice choice_{{0, 0}, 0};
  std::mutex mu_;
  std::vector<ComPtr<Slot>> slots_;  // guarded by mu_
};

}  // namespace javil::video
