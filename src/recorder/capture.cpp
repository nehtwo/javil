// Windows.Graphics.Capture: one session per monitor the target touches, or one for the window.
#include <windows.h>

#include <Windows.Graphics.Capture.Interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include "core/format.h"
#include "recorder/video_parts.h"
#include "recorder/window_rect.h"

namespace javil::video {

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;

struct Capture::Shared {
  struct Source {
    wgc::GraphicsCaptureItem item{nullptr};
    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    winrt::event_token frame_token{}, closed_token{};
    RectI bounds{0, 0, 0, 0};             // monitor sources: the monitor in virtual-desktop px
    winrt::Windows::Graphics::SizeInt32 pool_size{0, 0};
    bool got_frame = false;
  };

  std::mutex mu;  // held while a frame is handled; stop() flips `stopped` under it
  bool stopped = false;
  bool window = false;
  HWND hwnd = nullptr;  // window mode: whose client area is recorded
  RectI target{0, 0, 0, 0};
  std::vector<Source> sources;
  Compositor* compositor = nullptr;
  wdx::Direct3D11::IDirect3DDevice rt_device{nullptr};
  std::function<void(uint32_t)> on_closed;
  HANDLE all_framed = nullptr;  // manual-reset: every source delivered a frame

  void on_frame(size_t i) {
    std::lock_guard lock(mu);
    if (stopped) return;
    Source& s = sources[i];
    wgc::Direct3D11CaptureFrame frame = s.pool.TryGetNextFrame();
    if (!frame) return;
    ComPtr<ID3D11Texture2D> tex;
    auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    if (FAILED(access->GetInterface(IID_PPV_ARGS(&tex)))) return;
    const auto content = frame.ContentSize();
    if (window)  // the client area only, read now so a resize or a maximise is followed on the next frame
      compositor->copy_from_window(tex.Get(), window_crop(hwnd, {content.Width, content.Height}));
    else
      compositor->copy_from_monitor(tex.Get(), s.bounds, target);
    frame.Close();
    if (window && (content.Width != s.pool_size.Width || content.Height != s.pool_size.Height) &&
        content.Width > 0 && content.Height > 0) {
      // The window was resized: later frames come in buffers of the new size.
      s.pool_size = content;
      s.pool.Recreate(rt_device, wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, content);
    }
    if (!s.got_frame) {
      s.got_frame = true;
      bool all = true;
      for (const Source& o : sources) all = all && o.got_frame;
      if (all) SetEvent(all_framed);
    }
  }

  // On the thread that created the items (an STA that pumps messages). The callback runs under the mutex, so it
  // never fires once stop() has returned; it only sets an atomic and an event.
  void on_item_closed() {
    std::lock_guard lock(mu);
    if (stopped) return;
    if (on_closed) on_closed(window ? WindowClosed : MonitorLost);
  }
};

Capture::Capture() : shared_(std::make_shared<Shared>()) {
  shared_->all_framed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

Capture::~Capture() {
  stop();
  CloseHandle(shared_->all_framed);
}

HRESULT Capture::open(const CaptureTarget& target, const std::vector<MonitorInfo>& monitors) {
  try {
    auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    Shared& sh = *shared_;
    sh.window = target.mode == CaptureMode::Window;
    sh.target = even_rect(target.rect);
    sh.hwnd = reinterpret_cast<HWND>(target.hwnd);
    if (sh.window) {
      Shared::Source s;
      winrt::check_hresult(interop->CreateForWindow(reinterpret_cast<HWND>(target.hwnd),
                                                    winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                    winrt::put_abi(s.item)));
      sh.sources.push_back(std::move(s));
      return S_OK;
    }
    for (size_t i : target.monitors) {
      if (i >= monitors.size()) return E_INVALIDARG;
      Shared::Source s;
      s.bounds = monitors[i].bounds;
      winrt::check_hresult(interop->CreateForMonitor(reinterpret_cast<HMONITOR>(monitors[i].id),
                                                     winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                     winrt::put_abi(s.item)));
      sh.sources.push_back(std::move(s));
    }
    return sh.sources.empty() ? E_INVALIDARG : S_OK;
  } catch (const winrt::hresult_error& e) {
    return e.code();
  }
}

Size Capture::window_size() const {
  if (shared_->sources.empty()) return {0, 0};
  const auto s = shared_->sources[0].item.Size();
  const RectI crop = window_crop(shared_->hwnd, {s.Width, s.Height});
  return {crop.w(), crop.h()};
}

HRESULT Capture::start(const Gpu& gpu, Compositor& compositor, std::function<void(uint32_t)> on_closed, int fps) {
  Shared& sh = *shared_;
  sh.compositor = &compositor;
  sh.rt_device = gpu.rt_device;
  sh.on_closed = std::move(on_closed);
  try {
    // Handlers hold the shared state, not `this`, so a late WGC callback never touches a destroyed Capture.
    const std::weak_ptr<Shared> weak = shared_;
    for (size_t i = 0; i < sh.sources.size(); ++i) {
      Shared::Source& s = sh.sources[i];
      s.pool_size = s.item.Size();
      s.pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
          gpu.rt_device, wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, s.pool_size);
      s.frame_token = s.pool.FrameArrived([weak, i](auto&&, auto&&) {
        if (auto sp = weak.lock()) sp->on_frame(i);
      });
      s.closed_token = s.item.Closed([weak](auto&&, auto&&) {
        if (auto sp = weak.lock()) sp->on_item_closed();
      });
      s.session = s.pool.CreateCaptureSession(s.item);
      s.session.IsCursorCaptureEnabled(true);
      try {
        s.session.IsBorderRequired(false);
      } catch (const winrt::hresult_error&) {
        // Older builds: the yellow border stays. It is drawn around the target, never into the frames.
      }
      // A high-refresh monitor would otherwise deliver hundreds of frames a second; twice the recording rate is plenty.
      if (auto s5 = s.session.try_as<wgc::IGraphicsCaptureSession5>())
        s5.MinUpdateInterval(winrt::Windows::Foundation::TimeSpan{10'000'000 / (2 * fps)});
    }
    for (Shared::Source& s : sh.sources) s.session.StartCapture();
    return S_OK;
  } catch (const winrt::hresult_error& e) {
    stop();
    return e.code();
  }
}

bool Capture::wait_first_frames(DWORD ms) { return WaitForSingleObject(shared_->all_framed, ms) == WAIT_OBJECT_0; }

void Capture::stop() {
  Shared& sh = *shared_;
  {
    std::lock_guard lock(sh.mu);
    if (sh.stopped) return;
    sh.stopped = true;
  }
  for (Shared::Source& s : sh.sources) {
    try {
      if (s.pool) s.pool.FrameArrived(s.frame_token);
      if (s.item) s.item.Closed(s.closed_token);
      if (s.session) s.session.Close();
      if (s.pool) s.pool.Close();
    } catch (const winrt::hresult_error&) {
      // Already gone (the window or monitor closed); nothing left to release.
    }
    s.session = nullptr;
    s.pool = nullptr;
  }
}

}  // namespace javil::video
