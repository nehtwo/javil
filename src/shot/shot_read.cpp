#include "shot/shot_read.h"

#include <propvarutil.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <new>

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

constexpr HRESULT kBad = WINCODEC_ERR_BADIMAGE;

uint64_t next_id() {
  static std::atomic<uint64_t> n{0};
  return ++n;
}

HRESULT open_image(const std::wstring& path, HANDLE& file, ComPtr<IWICImagingFactory>& wic, ComPtr<IWICBitmapDecoder>& decoder,
                   bool& gif) {
  file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                     0, nullptr);
  if (file == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
  LARGE_INTEGER bytes{};
  if (!GetFileSizeEx(file, &bytes) || uint64_t(bytes.QuadPart) > kShotMostBytes) return kBad;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
  if (FAILED(hr)) return hr;
  GUID is{};
  hr = wic->CreateDecoderFromFileHandle(ULONG_PTR(file), &GUID_VendorMicrosoftBuiltIn, WICDecodeMetadataCacheOnDemand, &decoder);
  if (FAILED(hr) || FAILED(hr = decoder->GetContainerFormat(&is))) return hr;
  gif = is == GUID_ContainerFormatGif;
  return gif || is == GUID_ContainerFormatPng ? S_OK : kBad;
}

HRESULT pixels(IWICImagingFactory* wic, IWICBitmapSource* from, Size size, const GUID& format, std::vector<uint32_t>& out) {
  ComPtr<IWICFormatConverter> conv;
  HRESULT hr = wic->CreateFormatConverter(&conv);
  if (FAILED(hr) || FAILED(hr = conv->Initialize(from, format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
    return hr;
  out.resize(size_t(size.w) * size_t(size.h));
  return conv->CopyPixels(nullptr, UINT(size.w) * 4, UINT(out.size() * 4), reinterpret_cast<BYTE*>(out.data()));
}

HRESULT scaled(IWICImagingFactory* wic, IWICBitmapSource* from, Size size, Size fit, ClipFrame& out) {
  Size to = size;
  ComPtr<IWICBitmapSource> src = from;
  if (fit.w > 0 && fit.h > 0 && (size.w > fit.w || size.h > fit.h)) {
    const double s = std::min(double(fit.w) / size.w, double(fit.h) / size.h);
    to = {std::clamp(int(std::lround(size.w * s)), 1, fit.w), std::clamp(int(std::lround(size.h * s)), 1, fit.h)};
    ComPtr<IWICFormatConverter> conv;  // palettes cannot be scaled
    ComPtr<IWICBitmapScaler> scaler;
    HRESULT hr = wic->CreateFormatConverter(&conv);
    if (FAILED(hr) || FAILED(hr = conv->Initialize(from, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0,
                                                   WICBitmapPaletteTypeCustom)) ||
        FAILED(hr = wic->CreateBitmapScaler(&scaler)) ||
        FAILED(hr = scaler->Initialize(conv.Get(), UINT(to.w), UINT(to.h), WICBitmapInterpolationModeFant)))
      return hr;
    src = scaler;
  }
  const HRESULT hr = pixels(wic, src.Get(), to, GUID_WICPixelFormat32bppBGR, out.px);
  if (FAILED(hr)) return hr;
  out.w = to.w;
  out.h = to.h;
  out.id = next_id();
  return S_OK;
}

int number(IWICMetadataQueryReader* meta, const wchar_t* name, int otherwise) {
  PROPVARIANT v;
  PropVariantInit(&v);
  if (!meta || FAILED(meta->GetMetadataByName(name, &v))) return otherwise;
  const int n = v.vt == VT_UI1 ? v.bVal : v.vt == VT_UI2 ? v.uiVal : otherwise;
  PropVariantClear(&v);
  return n;
}

}  // namespace

HRESULT read_shot(const std::wstring& path, Size fit, Size& size, ClipFrame& out) {
  struct Closer {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~Closer() {
      if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
  } file;  // closed last
  ComPtr<IWICImagingFactory> wic;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  bool gif = false;
  try {
    HRESULT hr = open_image(path, file.h, wic, decoder, gif);
    if (FAILED(hr)) return hr;
    if (gif) {
      decoder.Reset();
      GifFrames frames;
      ClipFrame first;
      int ms = 0;
      if (FAILED(hr = frames.open(path)) || FAILED(hr = frames.next(first, ms))) return hr;
      size = frames.size();
      ComPtr<IWICBitmap> whole;
      hr = wic->CreateBitmapFromMemory(UINT(first.w), UINT(first.h), GUID_WICPixelFormat32bppBGR, UINT(first.w) * 4,
                                       UINT(first.px.size() * 4), reinterpret_cast<BYTE*>(first.px.data()), &whole);
      return FAILED(hr) ? hr : scaled(wic.Get(), whole.Get(), size, fit, out);
    }
    UINT w = 0, h = 0;
    if (FAILED(hr = decoder->GetFrame(0, &frame)) || FAILED(hr = frame->GetSize(&w, &h))) return hr;
    if (w == 0 || h == 0 || w > 65535 || h > 65535 || uint64_t(w) * h > kShotMostPixels) return kBad;
    size = {int(w), int(h)};
    return scaled(wic.Get(), frame.Get(), size, fit, out);
  } catch (const std::bad_alloc&) {
    return E_OUTOFMEMORY;
  }
}

GifFrames::~GifFrames() {
  decoder_.Reset();
  if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
}

HRESULT GifFrames::open(const std::wstring& path) {
  bool gif = false;
  UINT count = 0;
  HRESULT hr = open_image(path, file_, wic_, decoder_, gif);
  if (FAILED(hr)) return hr;
  if (!gif) return kBad;
  ComPtr<IWICMetadataQueryReader> meta;
  decoder_->GetMetadataQueryReader(&meta);
  size_ = {number(meta.Get(), L"/logscrdesc/Width", 0), number(meta.Get(), L"/logscrdesc/Height", 0)};
  if (size_.w <= 0 || size_.h <= 0 || uint64_t(size_.w) * uint64_t(size_.h) > kGifMostPixels) return kBad;
  if (FAILED(hr = decoder_->GetFrameCount(&count))) return hr;
  if (count == 0) return kBad;
  count_ = int(count);
  return S_OK;
}

HRESULT GifFrames::next(ClipFrame& out, int& ms) {
  ComPtr<IWICBitmapFrameDecode> frame;
  ComPtr<IWICMetadataQueryReader> meta;
  HRESULT hr = decoder_ ? decoder_->GetFrame(UINT(at_), &frame) : E_UNEXPECTED;
  UINT w = 0, h = 0;
  if (FAILED(hr) || FAILED(hr = frame->GetSize(&w, &h))) return hr;
  if (w == 0 || h == 0 || uint64_t(w) * h > kGifMostPixels) return kBad;
  frame->GetMetadataQueryReader(&meta);
  try {
    std::vector<uint32_t> px;
    if (FAILED(hr = pixels(wic_.Get(), frame.Get(), {int(w), int(h)}, GUID_WICPixelFormat32bppBGRA, px))) return hr;
    if (at_ == 0) canvas_.assign(size_t(size_.w) * size_t(size_.h), 0);
    else if (disposal_ == 3) canvas_ = before_;
    else if (disposal_ == 2)
      for (int y = drawn_.t; y < drawn_.b; ++y)
        std::fill_n(canvas_.begin() + ptrdiff_t(y) * size_.w + drawn_.l, std::max(0, drawn_.w()), 0u);
    const int left = number(meta.Get(), L"/imgdesc/Left", 0), top = number(meta.Get(), L"/imgdesc/Top", 0);
    drawn_ = {std::min(left, size_.w), std::min(top, size_.h), std::min(left + int(w), size_.w), std::min(top + int(h), size_.h)};
    disposal_ = number(meta.Get(), L"/grctlext/Disposal", 0);
    if (disposal_ == 3) before_ = canvas_;
    for (int y = drawn_.t; y < drawn_.b; ++y)
      for (int x = drawn_.l; x < drawn_.r; ++x)
        if (const uint32_t c = px[size_t(y - top) * w + size_t(x - left)]; c >> 24) canvas_[size_t(y) * size_t(size_.w) + size_t(x)] = c;
    out.px = canvas_;
  } catch (const std::bad_alloc&) {
    return E_OUTOFMEMORY;
  }
  out.w = size_.w;
  out.h = size_.h;
  out.id = next_id();
  const int cs = number(meta.Get(), L"/grctlext/Delay", 0);
  ms = cs < 2 ? 100 : cs * 10;  // as browsers show them
  at_ = (at_ + 1) % count_;
  return S_OK;
}

}  // namespace javil
