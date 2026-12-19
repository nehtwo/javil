// The D3D11 side of the video pipeline: the device, the canvas and the video processor (scale + BGRA -> NV12), and the
// webcam overlay and live drawing marks Direct2D draws on the way.
#include <windows.h>

#include <d2d1_1.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <algorithm>
#include <cstring>
#include <utility>

#include "core/camera_logic.h"
#include "core/video_logic.h"
#include "media/camera.h"
#include "recorder/video_parts.h"
#include "shot/shot_render.h"

namespace javil::video {

namespace {

ComPtr<IDXGIAdapter1> adapter_for(HMONITOR monitor) {
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return nullptr;
  ComPtr<IDXGIAdapter1> adapter;
  for (UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, &adapter)); ++a) {
    ComPtr<IDXGIOutput> output;
    for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, &output)); ++o) {
      DXGI_OUTPUT_DESC desc{};
      if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor) return adapter;
    }
  }
  return nullptr;
}

// A Direct2D bitmap over a BGRA texture of the recording's device.
HRESULT bitmap_on(ID2D1DeviceContext* dc, ID3D11Texture2D* tex, D2D1_BITMAP_OPTIONS options, ID2D1Bitmap1** bmp) {
  ComPtr<IDXGISurface> surface;
  if (HRESULT hr = tex->QueryInterface(IID_PPV_ARGS(&surface)); FAILED(hr)) return hr;
  const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
      options, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
  return dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, bmp);
}

}  // namespace

static HRESULT create_device(IDXGIAdapter1* adapter, Gpu& gpu) {
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                      D3D_FEATURE_LEVEL_10_0};
  return D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                           D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels,
                           UINT(std::size(levels)), D3D11_SDK_VERSION, &gpu.device, nullptr, &gpu.context);
}

HRESULT create_gpu(HMONITOR monitor, Gpu& gpu) {
  // Multi-adapter desktops: everything runs on the adapter of the first monitor; WGC copies across if needed.
  const ComPtr<IDXGIAdapter1> adapter = adapter_for(monitor);
  HRESULT hr = create_device(adapter.Get(), gpu);
  // A monitor's adapter without video support (a basic display adapter, as in a VM with a shared GPU): the first
  // other hardware adapter that has it.
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(hr) && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    ComPtr<IDXGIAdapter1> other;
    for (UINT a = 0; FAILED(hr) && SUCCEEDED(factory->EnumAdapters1(a, &other)); ++a) {
      DXGI_ADAPTER_DESC1 desc{};
      if (FAILED(other->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
      if (adapter && other.Get() == adapter.Get()) continue;
      if (SUCCEEDED(create_device(other.Get(), gpu))) hr = S_OK;
    }
  }
  if (FAILED(hr)) return hr;
  ComPtr<ID3D11Multithread> mt;
  if (FAILED(hr = gpu.context.As(&mt))) return hr;
  mt->SetMultithreadProtected(TRUE);
  ComPtr<IDXGIDevice> dxgi;
  if (FAILED(hr = gpu.device.As(&dxgi))) return hr;
  winrt::com_ptr<::IInspectable> inspectable;
  if (FAILED(hr = CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), inspectable.put()))) return hr;
  gpu.rt_device = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
  return S_OK;
}

namespace {
// The device lock, always taken before mu_ wherever mu_ is held around device calls. The capture callback can run with
// the device lock already held (seen on Windows 10) and then waits for mu_: taking mu_ first would deadlock against it.
class DeviceLock {
 public:
  explicit DeviceLock(ID3D11Multithread* mt) : mt_(mt) {
    if (mt_) mt_->Enter();
  }
  ~DeviceLock() {
    if (mt_) mt_->Leave();
  }
  DeviceLock(const DeviceLock&) = delete;
  DeviceLock& operator=(const DeviceLock&) = delete;

 private:
  ID3D11Multithread* mt_;
};
}  // namespace

HRESULT Compositor::init(const Gpu& gpu, Size canvas, Size out, bool window_mode, Size window_alloc, bool may_switch) {
  ctx_ = gpu.context;
  out_ = out;
  window_mode_ = window_mode;
  may_switch_ = may_switch;
  content_ = canvas;
  screen_ = canvas;
  alloc_ = window_mode || may_switch ? Size{std::max(canvas.w, window_alloc.w), std::max(canvas.h, window_alloc.h)}
                                     : canvas;
  HRESULT hr;
  if (FAILED(hr = gpu.device.As(&vdev_)) || FAILED(hr = gpu.context.As(&vctx_)) || FAILED(hr = gpu.context.As(&mt_)))
    return hr;

  D3D11_TEXTURE2D_DESC td{};
  td.Width = UINT(alloc_.w);
  td.Height = UINT(alloc_.h);
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  if (FAILED(hr = gpu.device->CreateTexture2D(&td, nullptr, &canvas_))) return hr;
  {  // black until the first frame (and wherever no monitor covers the target)
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(hr = gpu.device->CreateRenderTargetView(canvas_.Get(), nullptr, &rtv))) return hr;
    const float black[4] = {0, 0, 0, 1};
    ctx_->ClearRenderTargetView(rtv.Get(), black);
  }

  D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
  cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
  cd.InputWidth = UINT(alloc_.w);
  cd.InputHeight = UINT(alloc_.h);
  cd.OutputWidth = UINT(out.w);
  cd.OutputHeight = UINT(out.h);
  cd.InputFrameRate = {60, 1};
  cd.OutputFrameRate = {60, 1};
  cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
  if (FAILED(hr = vdev_->CreateVideoProcessorEnumerator(&cd, &enum_))) return hr;
  UINT flags = 0;
  if (FAILED(hr = enum_->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &flags))) return hr;
  if (!(flags & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT)) return E_NOTIMPL;
  if (FAILED(hr = enum_->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &flags))) return hr;
  if (!(flags & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) return E_NOTIMPL;
  if (FAILED(hr = vdev_->CreateVideoProcessor(enum_.Get(), 0, &vp_))) return hr;

  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv{};
  iv.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
  if (FAILED(hr = vdev_->CreateVideoProcessorInputView(canvas_.Get(), enum_.Get(), &iv, &input_))) return hr;

  // Plain scaling: no vendor "enhancements" (they smear text). Full-range sRGB in, BT.709 studio-range YCbCr out;
  // the encoder's media types say the same.
  vctx_->VideoProcessorSetStreamFrameFormat(vp_.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
  vctx_->VideoProcessorSetStreamAutoProcessingMode(vp_.Get(), 0, FALSE);
  ComPtr<ID3D11VideoContext1> vctx1;
  if (SUCCEEDED(vctx_.As(&vctx1))) {
    vctx1->VideoProcessorSetStreamColorSpace1(vp_.Get(), 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    vctx1->VideoProcessorSetOutputColorSpace1(vp_.Get(), DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
  } else {
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE in{};
    in.RGB_Range = 0;  // 0-255
    in.YCbCr_Matrix = 1;
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE outcs{};
    outcs.RGB_Range = 0;
    outcs.YCbCr_Matrix = 1;  // BT.709
    outcs.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    vctx_->VideoProcessorSetStreamColorSpace(vp_.Get(), 0, &in);
    vctx_->VideoProcessorSetOutputColorSpace(vp_.Get(), &outcs);
  }
  const D3D11_VIDEO_COLOR black{};  // RGBA 0,0,0,0 -> letterbox bars
  vctx_->VideoProcessorSetOutputBackgroundColor(vp_.Get(), FALSE, &black);
  const RECT target{0, 0, out.w, out.h};
  vctx_->VideoProcessorSetOutputTargetRect(vp_.Get(), TRUE, &target);
  return S_OK;
}

HRESULT Compositor::make_output_view(ID3D11Texture2D* nv12, ID3D11VideoProcessorOutputView** view) {
  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov{};
  ov.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
  return vdev_->CreateVideoProcessorOutputView(nv12, enum_.Get(), &ov, view);
}

void Compositor::copy_from_monitor(ID3D11Texture2D* frame, RectI monitor, RectI target) {
  D3D11_TEXTURE2D_DESC fd{};
  frame->GetDesc(&fd);
  const auto c = monitor_copy(monitor, target, {int(fd.Width), int(fd.Height)});
  if (!c) return;
  const D3D11_BOX box{UINT(c->src.l), UINT(c->src.t), 0, UINT(c->src.r), UINT(c->src.b), 1};
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (mode_pending_ && !pending_window_) {  // AUTO back on the screen: the whole canvas from this frame on
    mode_pending_ = false;
    window_mode_ = false;
    content_ = screen_;
  }
  ctx_->CopySubresourceRegion(canvas_.Get(), 0, UINT(c->dst.x), UINT(c->dst.y), 0, frame, 0, &box);
}

void Compositor::copy_from_window(ID3D11Texture2D* frame, RectI crop) {
  D3D11_TEXTURE2D_DESC fd{};
  frame->GetDesc(&fd);
  const int l = std::max(crop.l, 0), t = std::max(crop.t, 0);
  const int w = std::min({crop.r - l, int(fd.Width) - l, alloc_.w});
  const int h = std::min({crop.b - t, int(fd.Height) - t, alloc_.h});
  if (w <= 0 || h <= 0) return;
  const D3D11_BOX box{UINT(l), UINT(t), 0, UINT(l + w), UINT(t + h), 1};
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (mode_pending_ && pending_window_) {  // AUTO on a game: letterboxed from this frame on
    mode_pending_ = false;
    window_mode_ = true;
  }
  ctx_->CopySubresourceRegion(canvas_.Get(), 0, 0, 0, 0, frame, 0, &box);
  content_ = {w, h};
}

HRESULT Compositor::set_window_mode(bool on) {
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (!may_switch_ || !canvas_) return E_UNEXPECTED;
  // Already showing that mode: nothing waits for a frame (a pending switch the other way is called off).
  mode_pending_ = window_mode_ != on;
  pending_window_ = on;
  return S_OK;
}

HRESULT Compositor::ensure_frame(const Gpu& gpu) {
  if (frame_ && frame_input_ && dc_ && frame_bmp_) return S_OK;
  const HRESULT hr = [&] {
    HRESULT hr;
    if (FAILED(hr = gpu.context.As(&mt_))) return hr;
    D3D11_TEXTURE2D_DESC td{};
    canvas_->GetDesc(&td);  // BGRA, render target and shader resource, the allocated size
    if (FAILED(hr = gpu.device->CreateTexture2D(&td, nullptr, &frame_))) return hr;
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv{};
    iv.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    if (FAILED(hr = vdev_->CreateVideoProcessorInputView(frame_.Get(), enum_.Get(), &iv, &frame_input_))) return hr;

    // Single-threaded: only the pacing thread draws. The D3D11 calls it makes are kept together under mt_ (see blit).
    ComPtr<ID2D1Factory1> factory;
    if (FAILED(hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()))) return hr;
    ComPtr<IDXGIDevice> dxgi;
    if (FAILED(hr = gpu.device.As(&dxgi))) return hr;
    ComPtr<ID2D1Device> d2d;
    if (FAILED(hr = factory->CreateDevice(dxgi.Get(), &d2d))) return hr;
    if (FAILED(hr = d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_))) return hr;
    dc_->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
    if (FAILED(hr = bitmap_on(dc_.Get(), frame_.Get(), D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                              &frame_bmp_)))
      return hr;
    dc_->SetTarget(frame_bmp_.Get());
    device_ = gpu.device;
    return S_OK;
  }();
  if (FAILED(hr)) {  // nothing uses a half-made frame: the camera and the marks turn on only after this succeeds
    if (dc_) dc_->SetTarget(nullptr);
    frame_bmp_.Reset();
    dc_.Reset();
    frame_input_.Reset();
    frame_.Reset();
  }
  return hr;
}

void Compositor::release_frame() {
  if (camera_ || marks_ || via_frame_) return;
  if (dc_) dc_->SetTarget(nullptr);
  frame_bmp_.Reset();
  dc_.Reset();
  frame_input_.Reset();
  frame_.Reset();
}

HRESULT Compositor::enable_camera(const Gpu& gpu, CameraAspect a, CameraSize s, CameraCorner c) {
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (HRESULT hr = ensure_frame(gpu); FAILED(hr)) return hr;
  cam_aspect_ = a;
  cam_size_ = s;
  cam_corner_ = c;
  camera_ = true;
  return S_OK;
}

void Compositor::update_camera(const CameraFrame& f) {
  if (f.w <= 0 || f.h <= 0 || f.px.size() < size_t(f.w) * size_t(f.h)) return;
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (!camera_) return;
  if (!cam_tex_ || cam_px_.w != f.w || cam_px_.h != f.h) {
    cam_bmp_.Reset();
    cam_tex_.Reset();
    cam_px_ = {0, 0};
    D3D11_TEXTURE2D_DESC td{};
    td.Width = UINT(f.w);
    td.Height = UINT(f.h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &cam_tex_))) return;
    if (FAILED(bitmap_on(dc_.Get(), cam_tex_.Get(), D2D1_BITMAP_OPTIONS_NONE, &cam_bmp_))) {
      cam_tex_.Reset();
      return;
    }
    cam_px_ = {f.w, f.h};
  }
  ctx_->UpdateSubresource(cam_tex_.Get(), 0, nullptr, f.px.data(), UINT(f.w) * 4, 0);
}

void Compositor::hide_camera() {
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  cam_bmp_.Reset();
  cam_tex_.Reset();
  cam_px_ = {0, 0};
}

void Compositor::drop_camera() {
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  camera_ = false;
  cam_bmp_.Reset();
  cam_tex_.Reset();
  cam_px_ = {0, 0};
  release_frame();
}

HRESULT Compositor::enable_marks(const Gpu& gpu) {
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (marks_failed_) return E_FAIL;
  if (marks_) return S_OK;
  if (!canvas_) return E_UNEXPECTED;  // before init
  ComPtr<ID3D11Multithread> mt;
  HRESULT hr = gpu.context.As(&mt);
  if (FAILED(hr)) return hr;
  // The capture and encoder threads may be running: everything below is one batch of device calls, as blit's.
  mt->Enter();
  hr = ensure_frame(gpu);
  if (SUCCEEDED(hr)) {
    // Transparent where nothing is drawn (erased ink included), drawn over the content with its own alpha.
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    const D2D1_SIZE_U px = D2D1::SizeU(UINT32(alloc_.w), UINT32(alloc_.h));
    hr = dc_->CreateBitmap(px, nullptr, 0, &props, &committed_bmp_);
    if (SUCCEEDED(hr)) hr = dc_->CreateBitmap(px, nullptr, 0, &props, &marks_bmp_);
  }
  if (FAILED(hr)) {  // nothing was drawn with it: leave nothing behind, and it is not marks_failed()
    marks_bmp_.Reset();
    committed_bmp_.Reset();
    release_frame();
  }
  mt->Leave();
  if (SUCCEEDED(hr)) marks_ = true;
  return hr;
}

void Compositor::set_marks(std::shared_ptr<const MarksSnapshot> m) {
  {
    std::lock_guard lock(pending_mu_);
    pending_.swap(m);
  }
  // The snapshot it replaces is freed here, outside the lock.
}

void Compositor::fail_marks(Released* released) {
  if (!marks_failed_) OutputDebugStringW(L"javil: live drawing dropped from the recording\n");
  marks_failed_ = true;
  marks_ = false;
  shown_ = nullptr;
  marks_bmp_.Reset();
  committed_bmp_.Reset();
  if (released) {
    released->drawn = std::move(marks_drawn_);
    released->committed = std::move(committed_drawn_);
  }
  marks_drawn_.reset();
  committed_drawn_.reset();
  release_frame();  // kept as a copy-through once a frame went through it (via_frame_)
}

std::shared_ptr<const MarksSnapshot> Compositor::marks_to_show() {
  if (!marks_) return nullptr;
  std::shared_ptr<const MarksSnapshot> m;
  {
    std::lock_guard lock(pending_mu_);
    m = pending_;
  }
  if (!m || (m->items.empty() && !m->live)) return nullptr;
  return m;
}

bool Compositor::draw_marks(const std::shared_ptr<const MarksSnapshot>& m, Released& released) {
  if (m == marks_drawn_) return true;
  // The committed items only when they changed (an item added, undo, clear, an eraser drag); the live item alone
  // goes over a copy of them, so a stroke being drawn costs the same however much is on screen.
  const bool same_items = committed_drawn_ && committed_drawn_->items.same(m->items);  // O(1): shared lists
  HRESULT hr = S_OK;
  if (!same_items) {
    dc_->SetTarget(committed_bmp_.Get());
    dc_->BeginDraw();
    dc_->Clear(D2D1::ColorF(0, 0, 0, 0));
    draw_items(dc_.Get(), m->items, nullptr, 0, 0);
    hr = dc_->EndDraw();
  }
  if (SUCCEEDED(hr) && m->live) {
    static const ItemList kNone;
    hr = marks_bmp_->CopyFromBitmap(nullptr, committed_bmp_.Get(), nullptr);
    if (SUCCEEDED(hr)) {
      dc_->SetTarget(marks_bmp_.Get());
      dc_->BeginDraw();
      draw_items(dc_.Get(), kNone, &*m->live, 0, 0);
      hr = dc_->EndDraw();
    }
  }
  dc_->SetTarget(frame_bmp_.Get());
  if (FAILED(hr)) {
    fail_marks(&released);
    return false;
  }
  if (!same_items) released.committed = std::exchange(committed_drawn_, m);
  released.drawn = std::exchange(marks_drawn_, m);
  shown_ = m->live ? marks_bmp_.Get() : committed_bmp_.Get();
  return true;
}

HRESULT Compositor::compose(bool cam, RectI r, RectI c, bool marks) {
  if (!frame_) return E_FAIL;
  const D3D11_BOX box{0, 0, 0, UINT(content_.w), UINT(content_.h), 1};
  ctx_->CopySubresourceRegion(frame_.Get(), 0, 0, 0, 0, canvas_.Get(), 0, &box);
  if (!cam && !marks) return S_OK;  // the canvas as is, through the frame texture
  dc_->BeginDraw();
  if (cam)
    dc_->DrawBitmap(cam_bmp_.Get(), D2D1::RectF(float(r.l), float(r.t), float(r.r), float(r.b)), 1.0f,
                    D2D1_INTERPOLATION_MODE_LINEAR, D2D1::RectF(float(c.l), float(c.t), float(c.r), float(c.b)));
  if (marks) {  // the camera goes under the marks, so people can draw on it too
    const D2D1_RECT_F all = D2D1::RectF(0, 0, float(content_.w), float(content_.h));
    dc_->DrawBitmap(shown_, all, 1.0f, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, all);
  }
  return dc_->EndDraw();
}

HRESULT Compositor::blit(ID3D11VideoProcessorOutputView* out) {
  Released released;  // snapshots this frame lets go of: freed after mu_ is unlocked
  std::shared_ptr<const MarksSnapshot> marks;
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  ID3D11VideoProcessorInputView* input = input_.Get();
  RectI r{}, c{};
  bool cam = false;
  if (camera_ && cam_bmp_) {
    r = camera_rect(content_, cam_aspect_, cam_size_, cam_corner_);
    c = camera_crop(cam_px_, cam_aspect_);
    cam = r.w() > 0 && r.h() > 0 && c.w() > 0 && c.h() > 0;
  }
  marks = marks_to_show();
  // The canvas with the camera and the marks drawn on it. Once a frame has gone through the frame texture, every
  // later one does too (a plain copy when there is nothing to draw): switching the video processor back to the
  // canvas can repeat the old, drawn picture for as long as the canvas is not written again (a still screen).
  if (via_frame_ || cam || marks) {
    // One batch of device calls: D2D sets pipeline state the capture and encoder threads must not interleave with.
    mt_->Enter();
    const bool with_marks = marks && draw_marks(marks, released);
    HRESULT drawn = compose(cam, r, c, with_marks);
    if (FAILED(drawn) && with_marks) {  // record this frame without the marks, and the rest too
      fail_marks(&released);
      drawn = compose(cam, r, c, false);
    }
    if (FAILED(drawn) && cam) drawn = compose(false, r, c, false);  // the canvas alone
    mt_->Leave();
    if (SUCCEEDED(drawn)) {
      input = frame_input_.Get();
      via_frame_ = true;
    }
  }
  const RECT src{0, 0, content_.w, content_.h};
  RECT dst{0, 0, out_.w, out_.h};
  if (window_mode_) {
    const RectI fit = fit_rect(content_, out_);
    dst = {fit.l, fit.t, fit.r, fit.b};
  }
  vctx_->VideoProcessorSetStreamSourceRect(vp_.Get(), 0, TRUE, &src);
  vctx_->VideoProcessorSetStreamDestRect(vp_.Get(), 0, TRUE, &dst);
  D3D11_VIDEO_PROCESSOR_STREAM stream{};
  stream.Enable = TRUE;
  stream.pInputSurface = input;
  return vctx_->VideoProcessorBlt(vp_.Get(), out, 0, 1, &stream);
}

HRESULT Compositor::read_back(ComPtr<ID3D11Texture2D>& staging, std::vector<uint32_t>& out, Size& content) {
  Released released;  // freed after mu_ is unlocked
  std::shared_ptr<const MarksSnapshot> marks;
  const DeviceLock device(mt_.Get());
  std::lock_guard lock(mu_);
  if (!staging) {
    D3D11_TEXTURE2D_DESC td{};
    canvas_->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Device> dev;
    ctx_->GetDevice(&dev);
    if (HRESULT hr = dev->CreateTexture2D(&td, nullptr, &staging); FAILED(hr)) return hr;
  }
  content = content_;
  const D3D11_BOX box{0, 0, 0, UINT(content_.w), UINT(content_.h), 1};
  ID3D11Texture2D* src = canvas_.Get();
  if ((marks = marks_to_show())) {  // the marks over the canvas
    mt_->Enter();
    bool ok = draw_marks(marks, released);
    if (ok && FAILED(compose(false, {}, {}, true))) {  // this frame and the rest without the marks
      fail_marks(&released);
      ok = false;
    }
    if (ok) src = frame_.Get();
    ctx_->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, src, 0, &box);
    mt_->Leave();
  } else {
    ctx_->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, src, 0, &box);
  }
  D3D11_MAPPED_SUBRESOURCE m{};
  if (HRESULT hr = ctx_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m); FAILED(hr)) return hr;
  out.resize(size_t(content_.w) * size_t(content_.h));
  for (int y = 0; y < content_.h; ++y)
    std::memcpy(out.data() + size_t(y) * size_t(content_.w), static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch,
                size_t(content_.w) * 4);
  ctx_->Unmap(staging.Get(), 0);
  return S_OK;
}

}  // namespace javil::video
