// javil_probe <file>: one line `video=<W>x<H> fps=<n> duration_ms=<d> audio=<0|1> channels=<c> rate=<r>
// audio_tracks=<n>`.
// javil_probe <file> --frame <ms> <png>: also saves the decoded frame at <ms> as a PNG (for checking a recording).
// javil_probe <file> --audio-rms [bucket_ms]: also decodes the sound and prints `audio_first_ms=.. audio_end_ms=..
// video_end_ms=.. audio_frames=..`, then `rms <start_ms> <value>` per bucket (default 1000 ms).
// javil_probe <file> --keyframes: also reads the video samples (not decoded) and prints `keyframes=<n>
// first_key_ms=<t> max_key_gap_ms=<g> frames=<n>` from their clean-point flags.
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
  int audio_tracks = 0;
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
    } else if (major == MFMediaType_Audio && info.audio_tracks++ == 0) {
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

// The end of the first video stream (last sample time + duration), read as compressed samples: nothing is decoded.
HRESULT video_end(const wchar_t* file, LONGLONG& end) {
  ComPtr<IMFSourceReader> reader;
  HRESULT hr = MFCreateSourceReaderFromURL(file, nullptr, &reader);
  if (FAILED(hr)) return hr;
  const DWORD vs = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
  reader->SetStreamSelection(vs, TRUE);
  ComPtr<IMFMediaType> native;
  if (FAILED(hr = reader->GetNativeMediaType(vs, 0, &native))) return hr;
  if (FAILED(hr = reader->SetCurrentMediaType(vs, nullptr, native.Get()))) return hr;
  end = 0;
  for (;;) {
    DWORD flags = 0;
    LONGLONG t = 0;
    ComPtr<IMFSample> sample;
    if (FAILED(hr = reader->ReadSample(vs, 0, nullptr, &flags, &t, &sample))) return hr;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return S_OK;
    if (!sample) continue;
    LONGLONG d = 0;
    sample->GetSampleDuration(&d);
    if (t + d > end) end = t + d;
  }
}

// Counts the video samples flagged as clean points (keyframes), when the first one is, and the longest stretch between
// two (or from the last one to the end).
HRESULT keyframes(const wchar_t* file) {
  ComPtr<IMFSourceReader> reader;
  HRESULT hr = MFCreateSourceReaderFromURL(file, nullptr, &reader);
  if (FAILED(hr)) return hr;
  const DWORD vs = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
  reader->SetStreamSelection(vs, TRUE);
  ComPtr<IMFMediaType> native;
  if (FAILED(hr = reader->GetNativeMediaType(vs, 0, &native))) return hr;
  if (FAILED(hr = reader->SetCurrentMediaType(vs, nullptr, native.Get()))) return hr;
  LONGLONG first = -1, last = -1, gap = 0, end = 0, count = 0, frames = 0;
  for (;;) {
    DWORD flags = 0;
    LONGLONG t = 0;
    ComPtr<IMFSample> sample;
    if (FAILED(hr = reader->ReadSample(vs, 0, nullptr, &flags, &t, &sample))) return hr;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    if (!sample) continue;
    ++frames;
    LONGLONG d = 0;
    sample->GetSampleDuration(&d);
    if (t + d > end) end = t + d;
    if (MFGetAttributeUINT32(sample.Get(), MFSampleExtension_CleanPoint, 0)) {
      ++count;
      if (first < 0) first = t;
      if (last >= 0 && t - last > gap) gap = t - last;
      last = t;
    }
  }
  if (last >= 0 && end - last > gap) gap = end - last;
  std::printf("keyframes=%lld first_key_ms=%.1f max_key_gap_ms=%.1f frames=%lld\n", count,
              double(first < 0 ? -1 : first) / 10'000, double(gap) / 10'000, frames);
  return S_OK;
}

// Decodes the first audio stream to float PCM and prints its first and end time, the video's end, and the RMS of
// each `bucket_ms` of sound (both channels, linear, 0..1) as `rms <start_ms> <value>`.
HRESULT audio_rms(const wchar_t* file, LONGLONG bucket_ms) {
  LONGLONG vend = 0;
  HRESULT hr = video_end(file, vend);
  if (FAILED(hr)) return hr;
  ComPtr<IMFSourceReader> reader;
  if (FAILED(hr = MFCreateSourceReaderFromURL(file, nullptr, &reader))) return hr;
  const DWORD as = DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
  reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
  if (FAILED(hr = reader->SetStreamSelection(as, TRUE))) return hr;
  ComPtr<IMFMediaType> pcm;
  MFCreateMediaType(&pcm);
  pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
  if (FAILED(hr = reader->SetCurrentMediaType(as, nullptr, pcm.Get()))) return hr;
  ComPtr<IMFMediaType> cur;
  if (FAILED(hr = reader->GetCurrentMediaType(as, &cur))) return hr;
  const UINT32 rate = MFGetAttributeUINT32(cur.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
  const UINT32 channels = MFGetAttributeUINT32(cur.Get(), MF_MT_AUDIO_NUM_CHANNELS, 0);
  if (rate == 0 || channels == 0) return E_FAIL;
  const LONGLONG bucket_frames = LONGLONG(rate) * bucket_ms / 1000;
  std::vector<double> sums;
  std::vector<LONGLONG> counts;
  LONGLONG first = -1, end = 0, frames_total = 0;
  for (;;) {
    DWORD flags = 0;
    LONGLONG t = 0;
    ComPtr<IMFSample> sample;
    if (FAILED(hr = reader->ReadSample(as, 0, nullptr, &flags, &t, &sample))) return hr;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    if (!sample) continue;
    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(hr = sample->ConvertToContiguousBuffer(&buf))) return hr;
    BYTE* data = nullptr;
    DWORD len = 0;
    if (FAILED(hr = buf->Lock(&data, nullptr, &len))) return hr;
    const float* f = reinterpret_cast<const float*>(data);
    const LONGLONG frames = LONGLONG(len / (4 * channels));
    if (first < 0) first = t;
    const LONGLONG f0 = t * rate / 10'000'000;  // this sample's first frame on the timeline
    for (LONGLONG i = 0; i < frames; ++i) {
      const LONGLONG b = (f0 + i) / bucket_frames;
      if (b < 0) continue;
      if (size_t(b) >= sums.size()) {
        sums.resize(size_t(b) + 1, 0.0);
        counts.resize(size_t(b) + 1, 0);
      }
      for (UINT32 c = 0; c < channels; ++c) sums[size_t(b)] += double(f[i * channels + c]) * f[i * channels + c];
      counts[size_t(b)] += channels;
    }
    buf->Unlock();
    frames_total += frames;
    end = t + frames * 10'000'000 / rate;
  }
  std::printf("audio_first_ms=%.1f audio_end_ms=%.1f video_end_ms=%.1f audio_frames=%lld\n",
              double(first < 0 ? 0 : first) / 10'000, double(end) / 10'000, double(vend) / 10'000, frames_total);
  for (size_t b = 0; b < sums.size(); ++b)
    std::printf("rms %lld %.4f\n", LONGLONG(b) * bucket_ms, counts[b] ? std::sqrt(sums[b] / double(counts[b])) : 0.0);
  return S_OK;
}

int run(int argc, wchar_t** argv) {
  const bool frame = argc == 5 && std::wcscmp(argv[2], L"--frame") == 0;
  const bool rms = (argc == 3 || argc == 4) && std::wcscmp(argv[2], L"--audio-rms") == 0;
  const bool keys = argc == 3 && std::wcscmp(argv[2], L"--keyframes") == 0;
  const LONGLONG bucket_ms = argc == 4 ? _wtoi64(argv[3]) : 1000;
  if (!(argc == 2 || frame || keys || (rms && bucket_ms > 0))) {
    std::fwprintf(stderr, L"usage: javil_probe <file> [--frame <ms> <png> | --audio-rms [bucket_ms] | --keyframes]\n");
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
  std::printf("video=%ux%u fps=%u duration_ms=%lld audio=%d channels=%u rate=%u audio_tracks=%d\n", info.w, info.h,
              info.fps, info.duration_ms, info.audio ? 1 : 0, info.channels, info.rate, info.audio_tracks);
  if (rms) {
    if (!info.audio) {
      std::fwprintf(stderr, L"no audio stream in %ls\n", argv[1]);
      return 1;
    }
    const HRESULT hr = audio_rms(argv[1], bucket_ms);
    if (FAILED(hr)) {
      std::fwprintf(stderr, L"audio: error 0x%08lx\n", (unsigned long)hr);
      return 1;
    }
  }
  if (keys) {
    const HRESULT hr = keyframes(argv[1]);
    if (FAILED(hr)) {
      std::fwprintf(stderr, L"keyframes: error 0x%08lx\n", (unsigned long)hr);
      return 1;
    }
  }
  if (frame) {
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
