// javil_probe <file>: one line `video=<W>x<H> fps=<n> duration_ms=<d> audio=<0|1> channels=<c> rate=<r>`.
// javil_probe <file> --frame <ms> <png>: also saves the decoded frame at <ms> as a PNG (for checking a recording).
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdio>
#include <cwchar>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

struct Info {
  UINT32 w = 0, h = 0, fps = 0;
  LONGLONG duration_ms = 0;
  bool audio = false;
  UINT32 channels = 0, rate = 0;
};

HRESULT probe(IMFSourceReader* reader, Info& info) {
  bool video = false;
  for (DWORD i = 0;; ++i) {
    ComPtr<IMFMediaType> type;
    const HRESULT hr = reader->GetNativeMediaType(i, 0, &type);
    if (hr == MF_E_INVALIDSTREAMNUMBER) break;
    if (FAILED(hr)) return hr;
    GUID major{};
    type->GetGUID(MF_MT_MAJOR_TYPE, &major);
    if (major == MFMediaType_Video && !video) {
      video = true;
      MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &info.w, &info.h);
      UINT32 num = 0, den = 0;
      MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &num, &den);
      info.fps = den ? UINT32(std::lround(double(num) / den)) : 0;
    } else if (major == MFMediaType_Audio && !info.audio) {
      info.audio = true;
      info.channels = MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_NUM_CHANNELS, 0);
      info.rate = MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
    }
  }
  PROPVARIANT pv;
  PropVariantInit(&pv);
  if (SUCCEEDED(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &pv))) {
    info.duration_ms = LONGLONG(pv.uhVal.QuadPart / 10'000);
    PropVariantClear(&pv);
  }
  return video ? S_OK : E_FAIL;
}

HRESULT save_png(const wchar_t* path, UINT32 w, UINT32 h, const BYTE* top, LONG pitch) {
  ComPtr<IWICImagingFactory> wic;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
  if (FAILED(hr)) return hr;
  // Copy into a top-down buffer with opaque alpha (RGB32 leaves the X byte undefined).
  std::vector<BYTE> pixels(size_t(w) * h * 4);
  for (UINT32 y = 0; y < h; ++y) {
    const BYTE* row = top + LONG_PTR(y) * pitch;
    BYTE* dst = pixels.data() + size_t(y) * w * 4;
    for (UINT32 x = 0; x < w; ++x) {
      dst[x * 4 + 0] = row[x * 4 + 0];
      dst[x * 4 + 1] = row[x * 4 + 1];
      dst[x * 4 + 2] = row[x * 4 + 2];
      dst[x * 4 + 3] = 255;
    }
  }
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapEncoder> enc;
  ComPtr<IWICBitmapFrameEncode> frame;
  if (FAILED(hr = wic->CreateStream(&stream))) return hr;
  if (FAILED(hr = stream->InitializeFromFilename(path, GENERIC_WRITE))) return hr;
  if (FAILED(hr = wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc))) return hr;
  if (FAILED(hr = enc->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return hr;
  if (FAILED(hr = enc->CreateNewFrame(&frame, nullptr))) return hr;
  if (FAILED(hr = frame->Initialize(nullptr))) return hr;
  if (FAILED(hr = frame->SetSize(w, h))) return hr;
  WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
  if (FAILED(hr = frame->SetPixelFormat(&fmt))) return hr;
  if (FAILED(hr = frame->WritePixels(h, w * 4, UINT(pixels.size()), pixels.data()))) return hr;
  if (FAILED(hr = frame->Commit())) return hr;
  return enc->Commit();
}

// Decodes the first video frame at or after `ms` into RGB32 and saves it.
HRESULT save_frame(const wchar_t* file, LONGLONG ms, const wchar_t* png) {
  ComPtr<IMFAttributes> attrs;
  HRESULT hr = MFCreateAttributes(&attrs, 1);
  if (FAILED(hr)) return hr;
  attrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
  ComPtr<IMFSourceReader> reader;
  if (FAILED(hr = MFCreateSourceReaderFromURL(file, attrs.Get(), &reader))) return hr;
  const DWORD vs = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  ComPtr<IMFMediaType> rgb;
  MFCreateMediaType(&rgb);
  rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
  if (FAILED(hr = reader->SetCurrentMediaType(vs, nullptr, rgb.Get()))) return hr;
  ComPtr<IMFMediaType> cur;
  if (FAILED(hr = reader->GetCurrentMediaType(vs, &cur))) return hr;
  UINT32 w = 0, h = 0;
  MFGetAttributeSize(cur.Get(), MF_MT_FRAME_SIZE, &w, &h);
  PROPVARIANT pos;
  PropVariantInit(&pos);
  pos.vt = VT_I8;
  pos.hVal.QuadPart = ms * 10'000;
  if (FAILED(hr = reader->SetCurrentPosition(GUID_NULL, pos))) return hr;
  for (;;) {
    DWORD flags = 0;
    LONGLONG t = 0;
    ComPtr<IMFSample> sample;
    if (FAILED(hr = reader->ReadSample(vs, 0, nullptr, &flags, &t, &sample))) return hr;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return MF_E_END_OF_STREAM;
    if (!sample || t < ms * 10'000 - 5'000) continue;  // seeking lands on a key frame before the target
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(hr = sample->ConvertToContiguousBuffer(&buf))) return hr;
    ComPtr<IMF2DBuffer> buf2d;
    BYTE* top = nullptr;
    LONG pitch = 0;
    if (SUCCEEDED(buf.As(&buf2d)) && SUCCEEDED(buf2d->Lock2D(&top, &pitch))) {
      hr = save_png(png, w, h, top, pitch);
      buf2d->Unlock2D();
      return hr;
    }
    BYTE* data = nullptr;
    if (FAILED(hr = buf->Lock(&data, nullptr, nullptr))) return hr;
    hr = save_png(png, w, h, data, LONG(w * 4));
    buf->Unlock();
    return hr;
  }
}

int run(int argc, wchar_t** argv) {
  if (argc != 2 && !(argc == 5 && std::wcscmp(argv[2], L"--frame") == 0)) {
    std::fwprintf(stderr, L"usage: javil_probe <file> [--frame <ms> <png>]\n");
    return 2;
  }
  ComPtr<IMFSourceReader> reader;
  if (FAILED(MFCreateSourceReaderFromURL(argv[1], nullptr, &reader))) {
    std::fwprintf(stderr, L"cannot open %ls\n", argv[1]);
    return 1;
  }
  Info info;
  if (FAILED(probe(reader.Get(), info))) {
    std::fwprintf(stderr, L"no video stream in %ls\n", argv[1]);
    return 1;
  }
  reader.Reset();
  std::printf("video=%ux%u fps=%u duration_ms=%lld audio=%d channels=%u rate=%u\n", info.w, info.h, info.fps,
              info.duration_ms, info.audio ? 1 : 0, info.channels, info.rate);
  if (argc == 5) {
    const HRESULT hr = save_frame(argv[1], _wtoi64(argv[3]), argv[4]);
    if (FAILED(hr)) {
      std::fwprintf(stderr, L"frame at %ls ms: error 0x%08lx\n", argv[3], (unsigned long)hr);
      return 1;
    }
  }
  return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
  if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return 1;
  const int rc = run(argc, argv);
  MFShutdown();
  CoUninitialize();
  return rc;
}
