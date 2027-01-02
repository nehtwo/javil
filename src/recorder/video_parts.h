#pragma once
// Internal pieces of VideoSession. Recorder process only.
#include <windows.h>

#include <d2d1_1.h>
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

#include "core/annotator.h"  // MarksSnapshot
#include "core/picker_logic.h"
#include "core/picture_times.h"
#include "core/resolution.h"
#include "core/settings.h"

namespace javil {
struct CameraFrame;
}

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
// Capture threads call copy_*; the pacing thread calls blit, read_back and the camera calls. A mutex orders them.
// set_marks is the exception: any thread, never waiting on a frame.
class Compositor {
 public:
  // `canvas` is the target size. Window mode allocates `window_alloc` (at least `canvas`) so a window that grows still
  // fits, and letterboxes the frame's content into the output; other modes stretch the whole canvas over it. With
  // `may_switch` (an AUTO replay) the room for a window is allocated too, so set_window_mode can turn it on later.
  HRESULT init(const Gpu& gpu, Size canvas, Size out, bool window_mode, Size window_alloc, bool may_switch = false);
  // AUTO replay: letterboxed window content (on) or the whole canvas stretched as a screen (off), from the first frame
  // the new source copies in. Until then the old picture keeps repeating as it was shown, never half of each. Any
  // thread, under the compositor's locks; E_UNEXPECTED unless init had `may_switch`.
  HRESULT set_window_mode(bool on);
  HRESULT make_output_view(ID3D11Texture2D* nv12, ID3D11VideoProcessorOutputView** view);

  // The part of `target` that a monitor at `monitor` shows.
  void copy_from_monitor(ID3D11Texture2D* frame, RectI monitor, RectI target);
  // The window's client area: `crop` (frame px, from window_crop) of the frame, put at the canvas's top-left.
  void copy_from_window(ID3D11Texture2D* frame, RectI crop);
  // The webcam overlay: a frame texture of the canvas's size and a Direct2D context on the same device. Until it
  // succeeds (and after drop_camera) blit reads the canvas alone.
  HRESULT enable_camera(const Gpu& gpu, CameraAspect a, CameraSize s, CameraCorner c);
  // Uploads `f` into the camera texture (made again when the frame size changes); blit draws it from then on.
  void update_camera(const CameraFrame& f);
  void hide_camera();  // the camera stays enabled but shows nothing until its next frame (a replay waiting to retry)
  void drop_camera();  // no camera from now on; releases what enable_camera made (but what the marks still use)
  // Live drawing: transparent marks bitmaps of the allocated size on the same Direct2D context (and the frame
  // texture, if the camera has not made it). Any thread after init, while recording (it holds the lock and the
  // device for as long as it takes); idempotent. A failure leaves nothing made and is not marks_failed(): no marks
  // were drawn yet.
  HRESULT enable_marks(const Gpu& gpu);
  // The marks to draw from now on, in content pixels from the top-left. Any thread; it only swaps a pointer. The
  // pacing thread renders a snapshot into the marks bitmap once, the first time it sees it.
  void set_marks(std::shared_ptr<const MarksSnapshot> m);
  // A marks step failed: the marks are off for the rest of the recording (each frame is recorded without them).
  bool marks_failed() const { return marks_failed_; }
  // With a camera frame and room for it, or marks to show: copies the content to the frame texture, draws the
  // camera's crop (camera_crop) into camera_rect(content) with linear filtering, then the marks over the content,
  // and scales that. Otherwise the canvas, as is: straight from the canvas until a frame has gone through the frame
  // texture, then through it (copied, nothing drawn) for the rest of the recording, so the video processor never
  // switches back to an input it may repeat a stale picture from.
  HRESULT blit(ID3D11VideoProcessorOutputView* out);
  // GIF recording: copies what the canvas shows (its top-left content px), with the marks drawn over it, into
  // `staging`, a CPU-readable texture made on first use, and reads it into `out` as top-down BGRA. `content` gets
  // its size. Never the camera.
  HRESULT read_back(ComPtr<ID3D11Texture2D>& staging, std::vector<uint32_t>& out, Size& content);

 private:
  // Under mu_. The frame texture, its input view and the Direct2D context over it, shared by the camera and the
  // marks; made once, released by release_frame once neither uses it.
  HRESULT ensure_frame(const Gpu& gpu);
  void release_frame();  // unless the camera or the marks use it, or a frame has gone through it (via_frame_)
  // Snapshots let go of under mu_, freed by the caller once it has unlocked (never under mu_ or mt_).
  struct Released {
    std::shared_ptr<const MarksSnapshot> drawn, committed;
  };
  // Releases the marks for good; marks_failed() from now on. The snapshots it held go to `released` if given.
  void fail_marks(Released* released = nullptr);
  // Under mu_: the newest snapshot when the marks are on and it has anything to draw, else null (then no GPU work).
  std::shared_ptr<const MarksSnapshot> marks_to_show();
  // Under mu_ and mt_: makes shown_ show `m` unless it already does. The committed items are rendered into
  // committed_bmp_ only when they differ from the last ones; a live item goes into marks_bmp_ over a copy of them.
  // False after a failure (fail_marks has run).
  bool draw_marks(const std::shared_ptr<const MarksSnapshot>& m, Released& released);
  // Under mu_ and mt_: the content into frame_, then the camera (if `cam`) and the marks (if `marks`) over it.
  HRESULT compose(bool cam, RectI cam_rect, RectI cam_crop, bool marks);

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
  // AUTO (init's `may_switch`): the canvas's screen size, and the mode the next copied frame turns on (pending_mode_
  // set: copy_from_window turns window mode on, copy_from_monitor turns it off and the content back to screen_).
  bool may_switch_ = false;
  Size screen_{0, 0};
  bool mode_pending_ = false;
  bool pending_window_ = false;
  // The camera (pacing thread only, under mu_): the frame blit scales when the camera is drawn, and its target bitmap.
  bool camera_ = false;
  CameraAspect cam_aspect_ = CameraAspect::Wide;
  CameraSize cam_size_ = CameraSize::Medium;
  CameraCorner cam_corner_ = CameraCorner::BottomRight;
  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11Multithread> mt_;
  ComPtr<ID3D11Texture2D> frame_;
  ComPtr<ID3D11VideoProcessorInputView> frame_input_;
  ComPtr<ID2D1DeviceContext> dc_;
  ComPtr<ID2D1Bitmap1> frame_bmp_;
  ComPtr<ID3D11Texture2D> cam_tex_;  // the newest camera frame
  ComPtr<ID2D1Bitmap1> cam_bmp_;
  Size cam_px_{0, 0};
  // A frame has gone to the video processor through frame_ (pacing thread, under mu_): every later one does too.
  bool via_frame_ = false;
  // The marks (pacing thread, under mu_): premultiplied target bitmaps of the allocated size, one with the committed
  // items and one with those plus the live item, the one blit shows, and the snapshots drawn in them (kept, so a new
  // snapshot is never mistaken for one of them).
  bool marks_ = false;
  ComPtr<ID2D1Bitmap1> committed_bmp_;
  ComPtr<ID2D1Bitmap1> marks_bmp_;
  ID2D1Bitmap1* shown_ = nullptr;
  std::shared_ptr<const MarksSnapshot> committed_drawn_;
  std::shared_ptr<const MarksSnapshot> marks_drawn_;
  std::atomic<bool> marks_failed_{false};
  // The newest snapshot set_marks handed over; its own small mutex, never held while drawing.
  std::mutex pending_mu_;
  std::shared_ptr<const MarksSnapshot> pending_;
};

// Windows.Graphics.Capture sessions: one per monitor the target touches, or one for the window.
class Capture {
 public:
  Capture();
  ~Capture();
  // Creates the capture items (no capture yet).
  HRESULT open(const CaptureTarget& target, const std::vector<MonitorInfo>& monitors);
  // Window mode: the size of the window's client area when the recording starts. Valid after open().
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

// Where an Encoder's writer goes: an MP4 file by URL (a normal recording), or a fragmented MP4 sink over a byte stream
// (replay; `path` is then unused).
struct EncoderTarget {
  std::wstring path;
  IMFByteStream* fragmented = nullptr;  // MFCreateFMPEG4MediaSink over this stream; the caller keeps it alive
};
// The defaults are a normal recording. `gop_seconds` > 0 asks the encoder for a keyframe every that many seconds, in
// frames of the choice that opened (an encoder that refuses is left alone).
struct EncoderOptions {
  bool allow_hardware = true;  // false (Settings' CPU encoder): only the software encoder is tried
  bool allow_software = true;  // false (replay): hardware only; MF_E_TOPO_CODEC_NOT_FOUND when none opens
  int gop_seconds = 0;
  std::shared_ptr<PictureTimes> times;  // is told when each picture was taken; may be null
};

// The MP4 sink writer with its H.264 stream and a pool of NV12 frames.
class Encoder {
 public:
  Encoder();
  ~Encoder();
  // Opens `target` for `want`. Without `opt.allow_hardware` (Settings' CPU encoder) only the software encoder is tried;
  // without `opt.allow_software` only hardware ones.
  // When a hardware encoder refuses a choice with a capability error
  // (is_encoder_capability_error), the same choice is retried at align16_down of its size, then the choice steps
  // down (next_step_down from `src`); any other hardware failure goes straight to the software encoder at `want`,
  // which steps down on any failure. `stepped` is set when the result is a step down from `want` (an aligned `want`
  // is not one). With `audio_tracks` (0 = no sound; track 0 is the mix), every writer also gets that many AAC
  // streams (48 kHz stereo, 192 kbps, fed 16-bit PCM). If the writer refuses any of those streams, the same choice
  // is opened again with the mix alone (when there were more tracks; audio_streams() then has one entry and the
  // sound is kept), and if that is refused too, without sound: audio stays off (audio_refused()). The first time
  // BeginWriting fails with audio on, the same choice is also tried once without audio: if that works, audio was the
  // cause (audio_refused()); if not, stepping down goes on with audio. A fragmented stream cannot be rewound: once a
  // refused writer has put bytes into it, the choices that follow fail with MF_E_INVALIDREQUEST.
  HRESULT open(const Gpu& gpu, const EncoderTarget& target, Size src, EncodeChoice want, int audio_tracks,
               const EncoderOptions& opt, bool& stepped);
  EncodeChoice choice() const { return choice_; }
  bool hardware() const { return hardware_; }  // the open writer uses a hardware encoder
  IMFSinkWriter* writer() const { return writer_.Get(); }
  const std::vector<DWORD>& audio_streams() const { return audio_streams_; }  // empty without audio
  bool audio_refused() const { return audio_refused_; }
  // NV12 frames: the pool starts at kMinFrames and grows to kMaxFrames while the encoder holds on to more.
  static constexpr size_t kMinFrames = 3;
  static constexpr size_t kMaxFrames = 8;
  // Renders the canvas into a free NV12 frame and writes it at tick `tick`. S_FALSE: every frame was still held by
  // the encoder after waiting up to `wait_ms`, so the tick was skipped.
  HRESULT write(Compositor& compositor, int64_t tick, DWORD wait_ms);
  // Writes interleaved stereo float frames starting at timeline frame `first_frame` (kMixRate) to audio track `track` (0 = the mix),
  // as 16-bit PCM. Call from one thread at a time (the pacing thread, then stop() after joining it).
  HRESULT write_audio(size_t track, int64_t first_frame, const std::vector<float>& stereo);
  HRESULT finalize();
  // Releases the writer without finalizing.
  void abandon();

  struct Slot;

 private:
  // Which step refused a writer.
  enum class Refused { Nothing, Video, AudioStream, BeginWriting };
  HRESULT try_open(const EncoderTarget& target, int gop_seconds, EncodeChoice c, bool hardware, int audio,
                   Refused& refused);
  HRESULT add_slot(Compositor& compositor);

  ComPtr<ID3D11Device> device_;
  ComPtr<IMFDXGIDeviceManager> manager_;
  UINT reset_token_ = 0;
  ComPtr<IMFSinkWriter> writer_;
  ComPtr<IMFMediaSink> sink_;  // fragmented target only; shut down by abandon()
  DWORD stream_ = 0;
  std::vector<DWORD> audio_streams_;
  bool audio_refused_ = false;
  bool hardware_ = false;
  std::vector<int16_t> pcm_;  // write_audio's scratch
  EncodeChoice choice_{{0, 0}, 0};
  std::shared_ptr<PictureTimes> times_;
  std::mutex mu_;
  std::vector<ComPtr<Slot>> slots_;  // guarded by mu_
};

}  // namespace javil::video
