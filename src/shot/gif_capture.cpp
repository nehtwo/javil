#include "shot/gif_capture.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

#include "core/gif_logic.h"
#include "core/resolution.h"
#include "core/selection.h"
#include "recorder/recorder_main.h"
#include "recorder/session_ui.h"
#include "recorder/video_parts.h"

namespace javil {

struct GifRecorder::Impl {
  video::Gpu gpu;
  video::Capture capture;
  video::Compositor compositor;
  SessionUi ui;
  std::thread pacer;
  HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::atomic<bool> posted{false};
  GifClip* clip = nullptr;
  HWND notify = nullptr;
  UINT done_msg = 0;
  Size out{0, 0};

  ~Impl() {
    if (stop_event) CloseHandle(stop_event);
  }

  // Tells the window once, whatever ended the recording.
  void end(End why) {
    if (!posted.exchange(true)) PostMessageW(notify, done_msg, why, 0);
  }

  // Every 1/kGifCaptureFps s: the canvas, scaled (letterboxed when a window changed shape) into a frame.
  void pace() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LARGE_INTEGER f{}, t0{}, now{};
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    std::vector<uint32_t> canvas, scaled, frame(size_t(out.w) * size_t(out.h));
    for (int k = 0;; ++k) {
      QueryPerformanceCounter(&now);
      const int64_t due = t0.QuadPart + int64_t(k) * f.QuadPart / kGifCaptureFps;
      const DWORD wait = due > now.QuadPart ? DWORD((due - now.QuadPart) * 1000 / f.QuadPart) : 0;
      if (WaitForSingleObject(stop_event, wait) == WAIT_OBJECT_0) break;
      Size content{0, 0};
      if (FAILED(compositor.read_back(staging, canvas, content)) || content.w <= 0 || content.h <= 0) {
        end(Failed);
        break;
      }
      const RectI fit = content == out ? RectI{0, 0, out.w, out.h} : fit_rect(content, out);
      if (fit.w() == out.w && fit.h() == out.h) {
        scale_bgra(canvas.data(), content, content.w, frame.data(), out);
      } else {
        std::fill(frame.begin(), frame.end(), 0xFF000000u);
        scaled.resize(size_t(std::max(fit.w(), 1)) * size_t(std::max(fit.h(), 1)));
        scale_bgra(canvas.data(), content, content.w, scaled.data(), {fit.w(), fit.h()});
        for (int y = 0; y < fit.h(); ++y)
          std::copy_n(scaled.begin() + ptrdiff_t(size_t(y) * size_t(fit.w())), fit.w(),
                      frame.begin() + ptrdiff_t(size_t(fit.t + y) * size_t(out.w) + size_t(fit.l)));
      }
      if (!clip->add(frame)) {
        end(Full);
        break;
      }
      if (k + 1 >= kGifMaxFrames) {
        end(TimeUp);
        break;
      }
    }
    CoUninitialize();
  }
};

GifRecorder::GifRecorder() : impl_(std::make_unique<Impl>()) {}

GifRecorder::~GifRecorder() { stop(); }

HRESULT GifRecorder::start(const CaptureTarget& target, ThemeId theme, GifClip& clip, HWND notify, UINT done_msg,
                           bool drawing, const std::wstring& ini) {
  Impl& s = *impl_;
  s.clip = &clip;
  s.notify = notify;
  s.done_msg = done_msg;
  const std::vector<MonitorInfo> monitors = enumerate_monitors(false);
  const bool window = target.mode == CaptureMode::Window;
  HMONITOR first = window ? MonitorFromWindow(reinterpret_cast<HWND>(target.hwnd), MONITOR_DEFAULTTONEAREST)
                   : target.monitors.empty() || target.monitors[0] >= monitors.size()
                       ? nullptr
                       : reinterpret_cast<HMONITOR>(monitors[target.monitors[0]].id);
  HRESULT hr = video::create_gpu(first, s.gpu);
  if (FAILED(hr) || FAILED(hr = s.capture.open(target, monitors))) return hr;
  const RectI rect = even_rect(target.rect);
  Size canvas{rect.w(), rect.h()};
  if (window) {
    const Size ws = s.capture.window_size();
    canvas = {ws.w & ~1, ws.h & ~1};
  }
  if (canvas.w < 2 || canvas.h < 2) return E_INVALIDARG;
  s.out = gif_size(canvas, GifQuality::High);
  clip.reset(s.out);
  const RectI desk = desktop_bounds(monitors);
  if (FAILED(hr = s.compositor.init(s.gpu, canvas, canvas, window, {desk.w(), desk.h()}))) return hr;
  Impl* p = &s;
  hr = s.capture.start(s.gpu, s.compositor, [p](uint32_t) { p->end(SourceGone); }, 2 * kGifCaptureFps);
  if (FAILED(hr)) {
    s.capture.stop();
    return hr;
  }
  s.capture.wait_first_frames(1000);
  // The marks layer read_back draws over each frame is made the first time drawing turns on. If it cannot be made,
  // drawing is withdrawn (it could not be recorded) and the GIF goes on without marks.
  s.ui.create(target, theme, [p] { p->end(Stopped); },
              {drawing, ini, [p](std::shared_ptr<const MarksSnapshot> m) { p->compositor.set_marks(std::move(m)); },
               [p] { return SUCCEEDED(p->compositor.enable_marks(p->gpu)); }});
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  s.ui.show(now.QuadPart);
  s.pacer = std::thread([p] { p->pace(); });
  return S_OK;
}

void GifRecorder::stop() {
  Impl& s = *impl_;
  s.ui.finish_drawing();  // before the pacer stops: text being typed is in the last frames
  if (s.stop_event) SetEvent(s.stop_event);
  if (s.pacer.joinable()) s.pacer.join();
  s.capture.stop();
  s.ui.destroy();
}

bool GifRecorder::in_use() const { return impl_->ui.in_use(); }

}  // namespace javil
