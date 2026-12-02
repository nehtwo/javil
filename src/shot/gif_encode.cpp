#include "shot/gif_encode.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

HRESULT set_bytes(IWICMetadataQueryWriter* w, const wchar_t* name, const unsigned char* data, ULONG n) {
  PROPVARIANT v{};
  v.vt = VT_UI1 | VT_VECTOR;
  v.caub.cElems = n;
  v.caub.pElems = const_cast<unsigned char*>(data);
  return w->SetMetadataByName(name, &v);
}

bool encode(const std::wstring& path, Size size, const std::vector<GifRun>& runs,
            const std::function<bool(int, std::vector<uint32_t>&)>& frame,
            const std::function<bool(int, int)>& progress) {
  ComPtr<IWICImagingFactory> f;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
  ComPtr<IWICStream> stream;
  if (FAILED(f->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)))
    return false;
  ComPtr<IWICBitmapEncoder> enc;
  if (FAILED(f->CreateEncoder(GUID_ContainerFormatGif, nullptr, &enc)) ||
      FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)))
    return false;
  // NETSCAPE2.0, loop count 0: play forever.
  ComPtr<IWICMetadataQueryWriter> global;
  if (SUCCEEDED(enc->GetMetadataQueryWriter(&global))) {
    static const unsigned char app[] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
    static const unsigned char loop[] = {3, 1, 0, 0, 0};
    set_bytes(global.Get(), L"/appext/application", app, ULONG(sizeof app));
    set_bytes(global.Get(), L"/appext/data", loop, ULONG(sizeof loop));
  }
  std::vector<uint32_t> px;
  for (int i = 0; i < int(runs.size()); ++i) {
    if (!frame(i, px) || px.size() != size_t(size.w) * size_t(size.h)) return false;
    ComPtr<IWICBitmap> bmp;
    if (FAILED(f->CreateBitmapFromMemory(UINT(size.w), UINT(size.h), GUID_WICPixelFormat32bppBGR, UINT(size.w * 4),
                                         UINT(px.size() * 4), reinterpret_cast<BYTE*>(px.data()), &bmp)))
      return false;
    ComPtr<IWICPalette> pal;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreatePalette(&pal)) || FAILED(pal->InitializeFromBitmap(bmp.Get(), 256, FALSE)) ||
        FAILED(f->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(bmp.Get(), GUID_WICPixelFormat8bppIndexed, WICBitmapDitherTypeErrorDiffusion,
                                pal.Get(), 0.0, WICBitmapPaletteTypeCustom)))
      return false;
    ComPtr<IWICBitmapFrameEncode> fe;
    ComPtr<IPropertyBag2> props;
    if (FAILED(enc->CreateNewFrame(&fe, &props)) || FAILED(fe->Initialize(props.Get())) ||
        FAILED(fe->SetSize(UINT(size.w), UINT(size.h))))
      return false;
    WICPixelFormatGUID pf = GUID_WICPixelFormat8bppIndexed;
    if (FAILED(fe->SetPixelFormat(&pf)) || FAILED(fe->SetPalette(pal.Get()))) return false;
    ComPtr<IWICMetadataQueryWriter> meta;
    if (SUCCEEDED(fe->GetMetadataQueryWriter(&meta))) {
      PROPVARIANT d{};
      d.vt = VT_UI2;
      d.uiVal = USHORT(std::clamp(runs[size_t(i)].delay_cs, 2, 65535));  // browsers slow anything under 2 down
      meta->SetMetadataByName(L"/grctlext/Delay", &d);
      PROPVARIANT disp{};
      disp.vt = VT_UI1;
      disp.bVal = 1;  // keep: every frame is whole anyway
      meta->SetMetadataByName(L"/grctlext/Disposal", &disp);
    }
    if (FAILED(fe->WriteSource(conv.Get(), nullptr)) || FAILED(fe->Commit())) return false;
    if (progress && !progress(i + 1, int(runs.size()))) return false;
  }
  return SUCCEEDED(enc->Commit()) && SUCCEEDED(stream->Commit(STGC_DEFAULT));
}

}  // namespace

bool write_gif(const std::wstring& path, Size size, const std::vector<GifRun>& runs,
               const std::function<bool(int, std::vector<uint32_t>&)>& frame,
               const std::function<bool(int, int)>& progress) {
  if (runs.empty() || size.w <= 0 || size.h <= 0) return false;
  const bool ok = encode(path, size, runs, frame, progress);
  if (!ok) DeleteFileW(path.c_str());
  return ok;
}

}  // namespace javil
