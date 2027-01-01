// javil_clip_probe: makes test clips for the clip player, and checks it on them. Synthetic pictures and sounds only.
//
// make <out.mp4> --seconds <n> [--size <w>x<h>] [--fps <n>] [--tracks <n>] [--gop <frames>] [--rate <hz>] [--mono]
//   A dark picture with a moving bar; the first frame of every second is white. A row of 16 black or white squares at
//   the top left gives the frame's number, the lowest bit first. The first 20 ms of every second are a 3 kHz beep in
//   every sound track. Between beeps track k (from 2) is a quiet tone of 400 Hz x k, and track 1 is the sum of the
//   others; a single track is a 400 Hz tone. --tracks 0: no sound. Two or more tracks get names.
//   Prints `made frames=<n> tracks=<n> bytes=<n>`.
// check <clip.mp4> <the arguments it was made with> [--fit <w>x<h>]: its facts and pictures. --broken: expects errors.
#include <windows.h>

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "clips/clip_pictures.h"
#include "clips/clip_reader.h"
#include "core/track_names.h"

using Microsoft::WRL::ComPtr;

namespace {

#define HR(x)                                                                                       \
  do {                                                                                              \
    const HRESULT hr_ = (x);                                                                        \
    if (FAILED(hr_)) {                                                                              \
      std::printf("FAIL %s line %d: 0x%08lx\n", #x, __LINE__, static_cast<unsigned long>(hr_)); \
      return hr_;                                                                                   \
    }                                                                                               \
  } while (0)

using javil::Size;

constexpr int kBits = 16;
constexpr double kPi = 3.14159265358979323846;

struct MakeArgs {
  std::wstring out;
  int seconds = 5, w = 1280, h = 720, fps = 60, tracks = 6, gop = 60, rate = 48000, channels = 2;
};

const wchar_t* arg(int argc, wchar_t** argv, const wchar_t* name) {
  for (int i = 2; i + 1 < argc; ++i)
    if (std::wcscmp(argv[i], name) == 0) return argv[i + 1];
  return nullptr;
}
bool flag(int argc, wchar_t** argv, const wchar_t* name) {
  for (int i = 2; i < argc; ++i)
    if (std::wcscmp(argv[i], name) == 0) return true;
  return false;
}
int number(int argc, wchar_t** argv, const wchar_t* name, int fallback) {
  const wchar_t* a = arg(argc, argv, name);
  return a ? _wtoi(a) : fallback;
}

// NV12. The squares are an eighteenth of the shorter side, so they survive scaling down.
void draw(const MakeArgs& a, int64_t n, uint8_t* p) {
  const size_t w = size_t(a.w), h = size_t(a.h);
  const bool flash = n % a.fps == 0;
  std::memset(p, flash ? 235 : 40, w * h);
  std::memset(p + w * h, 128, w * h / 2);
  const int cell = std::min(a.w, a.h) / (kBits + 2);
  if (!flash) {
    const int x = int(n * 7 % std::max(1, a.w - cell));
    for (int y = a.h / 2; y < a.h / 2 + cell; ++y) std::memset(p + size_t(y) * w + x, 180, size_t(cell));
  }
  for (int b = 0; b < kBits; ++b)
    for (int y = cell; y < 2 * cell; ++y)
      std::memset(p + size_t(y) * w + size_t(cell * (b + 1)), n >> b & 1 ? 235 : 16, size_t(cell));
}

double track_sample(const MakeArgs& a, int track, int64_t i) {
  const int64_t in_second = i % a.rate;
  if (in_second < a.rate / 50) return 0.15 * std::sin(2 * kPi * 3000 * double(in_second) / a.rate);
  return 0.05 * std::sin(2 * kPi * 400 * (track + 1) * double(in_second) / a.rate);
}
double sample_of(const MakeArgs& a, int track, int64_t i) {
  if (track > 0 || a.tracks == 1) return track_sample(a, track, i);
  double sum = 0;
  for (int t = 1; t < a.tracks; ++t) sum += track_sample(a, t, i);
  return sum;
}

HRESULT put(IMFSinkWriter* w, DWORD stream, const void* data, size_t n, LONGLONG at, LONGLONG length) {
  ComPtr<IMFMediaBuffer> buf;
  HR(MFCreateMemoryBuffer(DWORD(n), &buf));
  BYTE* p = nullptr;
  HR(buf->Lock(&p, nullptr, nullptr));
  std::memcpy(p, data, n);
  buf->Unlock();
  buf->SetCurrentLength(DWORD(n));
  ComPtr<IMFSample> s;
  HR(MFCreateSample(&s));
  s->AddBuffer(buf.Get());
  s->SetSampleTime(at);
  s->SetSampleDuration(length);
  HR(w->WriteSample(stream, s.Get()));
  return S_OK;
}

HRESULT video_type(const MakeArgs& a, const GUID& subtype, ComPtr<IMFMediaType>& t) {
  HR(MFCreateMediaType(&t));
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  t->SetGUID(MF_MT_SUBTYPE, subtype);
  t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
  t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
  MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, UINT32(a.w), UINT32(a.h));
  MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, UINT32(a.fps), 1);
  return MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
}

HRESULT audio_type(const MakeArgs& a, const GUID& subtype, ComPtr<IMFMediaType>& t) {
  HR(MFCreateMediaType(&t));
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  t->SetGUID(MF_MT_SUBTYPE, subtype);
  t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(a.rate));
  t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, UINT32(a.channels));
  return t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
}

HRESULT make(const MakeArgs& a) {
  ComPtr<IMFAttributes> at;
  HR(MFCreateAttributes(&at, 2));
  at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, FALSE);
  ComPtr<IMFSinkWriter> w;
  HR(MFCreateSinkWriterFromURL(a.out.c_str(), nullptr, at.Get(), &w));
  ComPtr<IMFMediaType> out, in;
  HR(video_type(a, MFVideoFormat_H264, out));
  out->SetUINT32(MF_MT_AVG_BITRATE, 16'000'000);
  out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
  HR(video_type(a, MFVideoFormat_NV12, in));
  in->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(a.w));
  DWORD video = 0;
  HR(w->AddStream(out.Get(), &video));
  ComPtr<IMFAttributes> enc;
  HR(MFCreateAttributes(&enc, 2));
  enc->SetUINT32(CODECAPI_AVEncMPVGOPSize, UINT32(a.gop));
  HR(w->SetInputMediaType(video, in.Get(), enc.Get()));
  std::vector<DWORD> sound;
  for (int t = 0; t < a.tracks; ++t) {
    ComPtr<IMFMediaType> aac, pcm;
    HR(audio_type(a, MFAudioFormat_AAC, aac));
    aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, a.channels == 2 ? 24000 : 12000);
    HR(audio_type(a, MFAudioFormat_PCM, pcm));
    DWORD s = 0;
    HR(w->AddStream(aac.Get(), &s));
    HR(w->SetInputMediaType(s, pcm.Get(), nullptr));
    sound.push_back(s);
  }
  HR(w->BeginWriting());
  const int64_t frames = int64_t(a.seconds) * a.fps;
  std::vector<uint8_t> px(size_t(a.w) * size_t(a.h) * 3 / 2);
  std::vector<int16_t> pcm;
  for (int64_t n = 0; n < frames; ++n) {
    draw(a, n, px.data());
    const LONGLONG t0 = n * 10'000'000 / a.fps, t1 = (n + 1) * 10'000'000 / a.fps;
    HR(put(w.Get(), video, px.data(), px.size(), t0, t1 - t0));
    const int64_t i0 = n * a.rate / a.fps, i1 = (n + 1) * a.rate / a.fps;
    for (int t = 0; t < a.tracks; ++t) {
      pcm.clear();
      for (int64_t i = i0; i < i1; ++i)
        for (int c = 0; c < a.channels; ++c) pcm.push_back(int16_t(std::lround(32767 * sample_of(a, t, i))));
      HR(put(w.Get(), sound[size_t(t)], pcm.data(), pcm.size() * 2, i0 * 10'000'000 / a.rate,
             (i1 - i0) * 10'000'000 / a.rate));
    }
  }
  HR(w->Finalize());
  w.Reset();
  if (a.tracks > 1) {
    const std::vector<std::wstring> all{L"Mix", L"Mic", L"Game", L"Discord", L"Browser", L"Other"};
    std::vector<std::wstring> names;
    for (int t = 0; t < a.tracks; ++t)
      names.push_back(size_t(t) < all.size() ? all[size_t(t)] : L"app" + std::to_wstring(t) + L".exe");
    if (!javil::append_track_names(a.out, names) || javil::read_track_names(a.out) != names) {
      std::printf("FAIL names\n");
      return E_FAIL;
    }
  }
  WIN32_FILE_ATTRIBUTE_DATA f{};
  GetFileAttributesExW(a.out.c_str(), GetFileExInfoStandard, &f);
  std::printf("made frames=%lld tracks=%d bytes=%llu\n", static_cast<long long>(frames), a.tracks,
              static_cast<unsigned long long>(uint64_t(f.nFileSizeHigh) << 32 | f.nFileSizeLow));
  return S_OK;
}

// The number that draw() put into the picture.
int number_in(const javil::ClipFrame& f) {
  const double cell = std::min(f.w, f.h) / double(kBits + 2);
  int n = 0;
  for (int b = 0; b < kBits; ++b)
    if ((f.px[size_t(cell * 1.5) * size_t(f.w) + size_t(cell * (b + 1.5))] >> 8 & 255) > 125) n |= 1 << b;
  return n;
}

// Renames the file and back, which a lock on it would refuse.
bool movable(const std::wstring& path) {
  const std::wstring other = path + L".moved";
  return MoveFileW(path.c_str(), other.c_str()) && MoveFileW(other.c_str(), path.c_str());
}

// Reads the facts and two pictures of a clip that `make` made with the same arguments, or with --broken expects errors.
int check(const MakeArgs& a, Size fit, bool broken) {
  int bad = 0;
  auto expect = [&](bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), ++bad;
  };
  const ULONGLONG start = GetTickCount64();
  javil::ClipDevice card;
  const HRESULT got_card = javil::make_clip_device(card);
  javil::ClipFacts facts;
  javil::ClipFrame pic;
  HRESULT hr = javil::read_facts(a.out, facts);
  expect(movable(a.out), "rename after the facts");
  if (broken) {
    const HRESULT picture = javil::read_picture(a.out, 1000, card, fit, pic);
    expect(FAILED(hr) || FAILED(picture), "an error");
    expect(GetTickCount64() - start < 2000, "an answer within 2 s");
    expect(movable(a.out), "rename after the picture");
    std::printf("broken facts=%08lx picture=%08lx in %llu ms\n", hr, picture, GetTickCount64() - start);
    return bad ? 1 : 0;
  }
  expect(SUCCEEDED(hr), "facts");
  expect(std::abs(facts.ms - a.seconds * 1000) <= 60, "length");
  expect(facts.w == a.w && facts.h == a.h && facts.fps == a.fps, "size and frame rate");
  expect(facts.tracks.size() == size_t(a.tracks), "sound tracks");
  if (a.tracks > 2) expect(facts.tracks == javil::read_track_names(a.out), "names");
  for (const bool on_card : {true, false}) {
    if (on_card && FAILED(got_card)) continue;
    for (const int ms : {1000, 1700, 0, a.seconds * 1000 + 5000}) {
      const ULONGLONG t = GetTickCount64();
      hr = javil::read_picture(a.out, ms, on_card ? card : javil::ClipDevice{}, fit, pic);
      expect(SUCCEEDED(hr), "picture");
      if (FAILED(hr)) continue;
      const int want = std::min(ms * a.fps / 1000, a.seconds * a.fps - 1), n = number_in(pic);
      std::printf("%s at %d ms: frame %d, %dx%d, %llu ms\n", on_card ? "card" : "processor", ms, n, pic.w, pic.h,
                  GetTickCount64() - t);
      expect(n == want, "the frame on screen then");
      expect(pic.w <= fit.w && pic.h <= fit.h && (pic.w >= fit.w - 1 || pic.h >= fit.h - 1), "fits");
    }
  }
  expect(movable(a.out), "rename after the pictures");

  // The worker, as the window uses it.
  HWND w = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  {
    javil::ClipPictures pictures(w, WM_APP);
    WIN32_FILE_ATTRIBUTE_DATA d{};
    GetFileAttributesExW(a.out.c_str(), GetFileExInfoStandard, &d);
    javil::ClipFile file{a.out, L"", L"", uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow, 1};
    javil::ClipFile gone = file;
    gone.path += L".gone";
    pictures.want({gone, file}, fit);
    MSG m;
    const ULONGLONG t = GetTickCount64();
    while (!pictures.get(file) && GetTickCount64() - t < 5000) {
      while (PeekMessageW(&m, w, 0, 0, PM_REMOVE)) {}
      Sleep(1);
    }
    const auto e = pictures.get(file), no = pictures.get(gone);
    expect(e && e->hr == S_OK && e->facts.tracks.size() == size_t(a.tracks), "the worker's entry");
    expect(e && number_in(e->picture) == (a.seconds > 1 ? a.fps : a.fps / 2), "the worker's picture");
    expect(no && FAILED(no->hr) && no->picture.px.empty(), "the worker's missing clip");
    gone = file;
    gone.written = 2;
    expect(!pictures.get(gone), "a changed file is another entry");
  }
  DestroyWindow(w);
  std::printf(bad ? "%d failed\n" : "all good\n", bad);
  return bad ? 1 : 0;
}

int run(int argc, wchar_t** argv) {
  if (argc < 3) return 2;
  if (std::wcscmp(argv[1], L"make") == 0 || std::wcscmp(argv[1], L"check") == 0) {
    MakeArgs a;
    a.out = argv[2];
    a.seconds = number(argc, argv, L"--seconds", a.seconds);
    if (const wchar_t* size = arg(argc, argv, L"--size"); size && swscanf_s(size, L"%dx%d", &a.w, &a.h) != 2) return 2;
    a.fps = number(argc, argv, L"--fps", a.fps);
    a.tracks = number(argc, argv, L"--tracks", a.tracks);
    a.gop = number(argc, argv, L"--gop", a.fps);
    a.rate = number(argc, argv, L"--rate", a.rate);
    if (flag(argc, argv, L"--mono")) a.channels = 1;
    if (a.seconds < 1 || a.fps < 1 || a.tracks < 0 || a.w < 64 || a.h < 64 || a.w % 2 || a.h % 2) return 2;
    if (argv[1][0] == L'm') return FAILED(make(a)) ? 1 : 0;
    Size fit{272, 156};
    if (const wchar_t* f = arg(argc, argv, L"--fit"); f && swscanf_s(f, L"%dx%d", &fit.w, &fit.h) != 2) return 2;
    return check(a, fit, flag(argc, argv, L"--broken"));
  }
  return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
  if (FAILED(MFStartup(MF_VERSION))) return 1;
  const int rc = run(argc, argv);
  MFShutdown();
  CoUninitialize();
  return rc;
}
