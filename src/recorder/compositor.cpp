// The D3D11 side of the video pipeline: the device, the canvas and the video processor (scale + BGRA -> NV12).
#include <windows.h>

#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <algorithm>
#include <cstring>

#include "core/video_logic.h"
#include "recorder/video_parts.h"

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

}  // namespace

HRESULT create_gpu(HMONITOR monitor, Gpu& gpu) {
  // Multi-adapter desktops: everything runs on the adapter of the first monitor; WGC copies across if needed.
  const ComPtr<IDXGIAdapter1> adapter = adapter_for(monitor);
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                      D3D_FEATURE_LEVEL_10_0};
  HRESULT hr = D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
                                 nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                                 levels, UINT(std::size(levels)), D3D11_SDK_VERSION, &gpu.device, nullptr,
                                 &gpu.context);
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

HRESULT Compositor::init(const Gpu& gpu, Size canvas, Size out, bool window_mode, Size window_alloc) {
  ctx_ = gpu.context;
  out_ = out;
  window_mode_ = window_mode;
  content_ = canvas;
  alloc_ = window_mode ? Size{std::max(canvas.w, window_alloc.w), std::max(canvas.h, window_alloc.h)} : canvas;
  HRESULT hr;
  if (FAILED(hr = gpu.device.As(&vdev_)) || FAILED(hr = gpu.context.As(&vctx_))) return hr;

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
  std::lock_guard lock(mu_);
  ctx_->CopySubresourceRegion(canvas_.Get(), 0, UINT(c->dst.x), UINT(c->dst.y), 0, frame, 0, &box);
}

void Compositor::copy_from_window(ID3D11Texture2D* frame, Size content) {
  D3D11_TEXTURE2D_DESC fd{};
  frame->GetDesc(&fd);
  const int w = std::min({content.w, int(fd.Width), alloc_.w});
  const int h = std::min({content.h, int(fd.Height), alloc_.h});
  if (w <= 0 || h <= 0) return;
  const D3D11_BOX box{0, 0, 0, UINT(w), UINT(h), 1};
  std::lock_guard lock(mu_);
  ctx_->CopySubresourceRegion(canvas_.Get(), 0, 0, 0, 0, frame, 0, &box);
  content_ = {w, h};
}

HRESULT Compositor::blit(ID3D11VideoProcessorOutputView* out) {
  std::lock_guard lock(mu_);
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
  stream.pInputSurface = input_.Get();
  return vctx_->VideoProcessorBlt(vp_.Get(), out, 0, 1, &stream);
}

HRESULT Compositor::read_back(ComPtr<ID3D11Texture2D>& staging, std::vector<uint32_t>& out, Size& content) {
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
  ctx_->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, canvas_.Get(), 0, &box);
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
