// javil_clip_probe: makes test clips for the clip player, and checks it on them. Synthetic pictures and sounds only.
//
// make <out.mp4> --seconds <n> [--size <w>x<h>] [--fps <n>] [--tracks <n>] [--gop <frames>] [--rate <hz>] [--mono]
//      [--quiet <k>] [--gap <n>] [--hole <from>,<to>]
//   A dark picture with a moving bar; the first frame of every second is white. A row of 16 black or white squares at
//   the top left gives the frame's number, the lowest bit first. The first 20 ms of every second are a 3 kHz beep in
//   every sound track. Between beeps track k (from 2) is a quiet tone of 400 Hz x k, and track 1 is the sum of the
//   others; a single track is a 400 Hz tone. --tracks 0: no sound. Two or more tracks get names.
//   --quiet: nothing on track k (from 2). --gap: no pictures 11 to 10 + n of every second.
//   --hole: no pictures from one second to another; up to the last one the sound goes on alone.
//   Prints `made frames=<n> tracks=<n> bytes=<n>`.
// check <clip.mp4> <the arguments it was made with> [--fit <w>x<h>]: its facts and pictures. --broken: expects errors.
// play <clip.mp4> <the same arguments> [--only <part>]: plays it at volume 0 and checks the pictures against the sound.
//   Parts: sync, seek, step, ticks, pause, files, lost, moved, again, rounds, loop, end, range; with --gap only: gaps.
// export <clip.mp4> <the same arguments> --to <new.mp4> [--from <ms>] [--until <ms>] [--crop <l>,<t>,<r>,<b>]
//      [--out-size <w>x<h>] [--out-fps <n>] [--bps <n>] [--ticks 1,0,1...] [--mix] [--cpu] [--strict] [--stop <permille>]:
//   saves part of it as a new clip and reads that back: every picture, the beeps, the tones, its length and its names.
#include <windows.h>

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <psapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "clips/clip_export.h"
#include "clips/clip_pictures.h"
#include "clips/clip_player.h"
#include "clips/clip_reader.h"
#include "clips/clip_tracks.h"
#include "core/clip_edit.h"
#include "core/moments.h"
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
  int seconds = 5, w = 1280, h = 720, fps = 60, tracks = 6, gop = 60, rate = 48000, channels = 2, quiet = 0, gap = 0;
  int noise = 0;  // see noise()
  int hole_from = 0, hole_to = 0;  // seconds
  bool has(int64_t n) const {  // picture n
    const int64_t i = n % fps;
    return (i <= 10 || i > 10 + gap) && (n < int64_t(hole_from) * fps || n >= int64_t(hole_to) * fps);
  }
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
  if (track + 1 == a.quiet) return 0;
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

// The lower half full of blocks that all change `a.noise` times a second: as hard to compress as a picture gets.
void noise(const MakeArgs& a, int64_t n, uint8_t* px) {
  uint32_t v = uint32_t(n * a.noise / a.fps) * 2654435761u + 1;
  for (int y = a.h / 2; y < a.h; y += 4)
    for (int x = 0; x < a.w; x += 4) {
      v ^= v << 13, v ^= v >> 17, v ^= v << 5;
      for (int i = 0; i < 4 && y + i < a.h; ++i)
        std::memset(px + size_t(y + i) * size_t(a.w) + size_t(x), 30 + int(v % 190), size_t(std::min(4, a.w - x)));
    }
  uint8_t* uv = px + size_t(a.w) * size_t(a.h);  // coloured too, in blocks of 16
  for (int y = a.h / 4; y < a.h / 2; ++y)
    for (int x = 0; x < a.w; ++x) uv[size_t(y) * size_t(a.w) + size_t(x)] = uint8_t((x / 16 + y / 8) % 3 * 24 + 104);
}

HRESULT make(const MakeArgs& a) {
  ComPtr<IMFAttributes> at;
  HR(MFCreateAttributes(&at, 2));
  at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, a.hole_to > 0);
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
    if (a.noise) noise(a, n, px.data());
    const LONGLONG t0 = n * 10'000'000 / a.fps, t1 = (n + 1) * 10'000'000 / a.fps;
    if (a.has(n)) HR(put(w.Get(), video, px.data(), px.size(), t0, t1 - t0));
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
  std::vector<int64_t> moments;  // one in every second
  for (int i = 0; i < a.seconds; ++i) moments.push_back(int64_t(i) * 1000 + 250);
  if (!javil::append_moments(a.out, moments)) return E_FAIL;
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

// What one player showed and mixed.
struct Heard {
  std::mutex mu;
  std::vector<float> sound;      // left, from frame `from`
  int64_t from = -1;
  struct Shown {
    int number;
    int64_t at, clock;  // hns; clock -1: nothing was running
  };
  std::vector<Shown> shown;
  void clear() {
    std::lock_guard l(mu);
    sound.clear();
    shown.clear();
    from = -1;
  }
};

double strength(const std::vector<float>& s, size_t from, size_t n, double hz) {  // of one tone
  double re = 0, im = 0;
  for (size_t i = 0; i < n && from + i < s.size(); ++i) {
    const double p = 2 * kPi * hz * double(i) / javil::kClipRate;
    re += s[from + i] * std::cos(p);
    im += s[from + i] * std::sin(p);
  }
  return 2 * std::sqrt(re * re + im * im) / double(n);
}

// Checks the player on a clip that `make` made with the same arguments.
int play(const MakeArgs& a, const wchar_t* only) {
  using javil::ClipPlayer;
  using State = ClipPlayer::State;
  int bad = 0;
  auto expect = [&](bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), ++bad;
  };
  auto part = [&](const wchar_t* name) { return !only || std::wcscmp(only, name) == 0; };
  // A copy, as one part deletes it.
  const std::wstring path = a.out + (only ? L"." + std::wstring(only) : L"") + L".play.mp4";
  CopyFileW(a.out.c_str(), path.c_str(), FALSE);
  Heard h;
  auto test = std::make_shared<javil::ClipPlayerTest>();
  test->mute = true;
  test->mixed = [&](const float* s, size_t n, int64_t at) {
    std::lock_guard l(h.mu);
    if (h.from < 0 || at != h.from + int64_t(h.sound.size())) h.sound.clear(), h.from = at;
    for (size_t i = 0; i < n; ++i) h.sound.push_back(s[i * 2]);
  };
  test->shown = [&](const javil::ClipFrame& f, int64_t clock) {
    std::lock_guard l(h.mu);
    h.shown.push_back({number_in(f), f.at, clock});
  };
  HWND w = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  ClipPlayer p(w, WM_APP, test);
  const Size size{1204, 676};
  auto pump = [&](int ms, const std::function<bool()>& done = {}) {
    const ULONGLONG end = GetTickCount64() + ULONGLONG(ms);
    while (GetTickCount64() < end && !(done && done())) {
      MSG m;
      while (PeekMessageW(&m, w, 0, 0, PM_REMOVE)) p.latest();
      Sleep(2);
    }
    return !done || done();
  };
  auto number = [&](const std::shared_ptr<const javil::ClipFrame>& f) { return f ? number_in(*f) : -1; };
  auto frame_at = [&](int64_t ms) { return int((ms * a.fps + 1) / 1000); };
  const int last = a.seconds * a.fps - 1;
  const double frame_ms = 1000.0 / a.fps;
  auto fresh = [&] {
    h.clear();
    p.open(path, size, true, false);
    return pump(3000, [&] { return p.latest() && p.state() == State::Playing && p.position_ms() > 0; });
  };

  if (part(L"sync")) {
    const ULONGLONG t = GetTickCount64();
    expect(fresh(), "it opens and plays");
    std::printf("first picture and sound after %llu ms\n", GetTickCount64() - t);
    const int secs = std::min(a.seconds - 1, 40);
    pump(secs * 1000);
    std::lock_guard l(h.mu);
    double worst = 0, early = 0;
    int wrong = 0;
    for (const Heard::Shown& s : h.shown) {
      wrong += s.number != int(std::llround(double(s.at) * a.fps / 1e7));
      if (s.clock < 0) continue;
      worst = std::max(worst, double(s.clock - s.at) / 1e4);
      early = std::min(early, double(s.clock - s.at) / 1e4);
    }
    // The beeps are where they were put, so the clock and the sound agree.
    double beep = 0;
    for (int s = 1; a.tracks && s < secs - 1; ++s) {
      const int64_t at = int64_t(s) * javil::kClipRate - h.from;
      if (at < 480 || size_t(at) + 960 > h.sound.size()) continue;
      size_t i = size_t(at) - 480;
      while (i < h.sound.size() && strength(h.sound, i, 48, 3000) < 0.09) ++i;
      beep = std::max(beep, std::fabs(double(int64_t(i) - at)) / 48.0);
    }
    std::printf("shown %zu in %d s, late by %.1f ms at most, early %.1f, beeps off by %.1f ms, wrong %d\n", h.shown.size(), secs,
                worst, early, beep, wrong);
    expect(wrong == 0, "the pictures are the clip's");
    expect(int(h.shown.size()) >= secs * a.fps * 98 / 100, "98 of 100 pictures are shown");
    expect(worst < 40 && early > -2 && beep < 3, "picture and sound within 40 ms");
  }
  if (part(L"seek")) {
    expect(fresh(), "it opens");
    p.play(false);
    std::mt19937 rnd(5);
    ULONGLONG slowest = 0;
    int wrong = 0;
    for (int i = 0; i < 200; ++i) {
      const int ms = int(rnd() % unsigned(a.seconds * 1000)), want = std::min(frame_at(ms), last);
      const ULONGLONG t = GetTickCount64();
      p.seek(ms);
      const bool got = pump(2000, [&] { return number(p.latest()) == want; });
      wrong += !got;
      if (!got) std::printf("seek %d: frame %d, not %d\n", ms, number(p.latest()), want);
      slowest = std::max(slowest, GetTickCount64() - t);
    }
    std::printf("200 jumps, %d wrong, slowest %llu ms\n", wrong, slowest);
    expect(wrong == 0, "every jump ends on its picture");
    // As when the bar is dragged: a new place every 15 ms, for 2 s.
    h.clear();
    for (int i = 0; i < 130; ++i) p.seek(a.seconds * 1000ll * i / 140), pump(15);
    const int end = frame_at(a.seconds * 1000ll * 129 / 140);
    expect(pump(1000, [&] { return number(p.latest()) == end; }), "the last of many jumps wins");
    std::printf("%zu pictures while dragging\n", h.shown.size());
    expect(h.shown.size() >= 10, "pictures while dragging");
    expect(p.state() == State::Paused, "still paused");
    p.seek(a.seconds * 500);
    h.clear();
    p.play(true);
    pump(500);
    std::lock_guard l(h.mu);
    expect(a.tracks == 0 || std::abs(h.from - a.seconds * 24000ll) < 48, "the sound goes on from there");
  }
  if (part(L"step")) {
    expect(fresh(), "it opens");
    pump(700);
    p.play(false);
    pump(100);
    int at = number(p.latest());
    bool ok = true;
    for (int i = 0; i < 12; ++i) p.step(1), ok = ok && pump(1000, [&] { return number(p.latest()) == at + 1; }), ++at;
    expect(ok, "steps on");
    for (int i = 0; i < 20; ++i) p.step(-1), ok = ok && pump(1000, [&] { return number(p.latest()) == at - 1; }), --at;
    expect(ok, "steps back");
    for (int i = 0; i < 5; ++i) p.step(-1);
    expect(pump(1000, [&] { return number(p.latest()) == at - 5; }), "steps back in a hurry");
    expect(std::abs(double(p.position_ms()) - (at - 5) * frame_ms) < 2, "the position follows");
  }
  if (part(L"ticks") && a.tracks > 3) {
    expect(fresh(), "it opens");
    std::vector<bool> on(size_t(a.tracks), true);
    double slowest = 0;
    for (int i = 0; i < 6; ++i) {
      pump(300 + 37 * i, {});
      on[3] = !on[3];
      int64_t clicked = 0;
      {
        std::lock_guard l(h.mu);
        clicked = p.position_ms();
      }
      p.set_tracks(on);
      pump(200);
      std::lock_guard l(h.mu);
      size_t s = size_t(std::max<int64_t>(0, clicked * 48 - h.from));
      const size_t from = s;
      // Track 3's tone: 1600 Hz. Beeps have none, so look past them.
      auto right = [&](size_t k) { return (strength(h.sound, k, 480, 1600) > 0.03) == on[3]; };
      while (s + 480 * 4 < h.sound.size() && !(right(s) && right(s + 480 * 3))) s += 48;
      slowest = std::max(slowest, double(s - from) / 48.0);
    }
    std::printf("a tick is heard after %.0f ms at most\n", slowest);
    expect(slowest <= 100, "ticks within 100 ms");
  }
  if (part(L"pause")) {
    expect(fresh(), "it opens");
    for (int i = 0; i < 30; ++i) p.play(i % 2 == 1), pump(i % 7 * 9);
    expect(p.state() == State::Playing, "playing after pauses");
    const int64_t was = p.position_ms();
    pump(600);
    const int64_t now = p.position_ms();
    std::printf("went on by %lld ms in 600\n", static_cast<long long>(now - was));
    expect(now - was > 400 && now - was < 700, "the clock goes on after pauses");
    p.play(false);
    const int64_t at = p.position_ms();
    pump(200);
    expect(p.position_ms() == at, "it stands while paused");
  }
  if (part(L"size")) {
    expect(fresh(), "it opens");
    pump(700);
    p.play(false);
    pump(200);
    const auto shows = [&](Size s, int n) {
      const auto f = p.latest();
      return f && number(f) == n && f->w <= s.w && f->h <= s.h && (f->w >= std::min(s.w, a.w) - 4 || f->h >= std::min(s.h, a.h) - 4);
    };
    for (bool ended : {false, true}) {
      if (ended) p.seek((a.seconds * a.fps - 1) * 1000ll / a.fps + 1), pump(500);
      const int64_t at = p.position_ms();
      const int n = number(p.latest());
      for (Size s : {Size{602, 338}, Size{2180, 1226}, Size{602, 338}, size}) {
        p.resize(s);
        expect(pump(1000, [&] { return shows(s, n); }), "paused: the same picture in the new size");
      }
      expect(p.position_ms() == at && p.state() != State::Playing, "it stays where it was");
      p.step(-1);
      expect(pump(1000, [&] { return number(p.latest()) == n - 1; }), "and steps from there");
    }
    p.seek(1000);
    p.play(true);
    pump(400);
    p.resize({602, 338});
    expect(pump(1000, [&] { return p.latest()->w <= 602; }) && p.state() == State::Playing, "playing: it goes on in the new size");
    const int64_t was = p.position_ms();
    pump(500);
    expect(p.position_ms() - was > 350 && p.position_ms() - was < 650, "without a break");
  }
  if (part(L"files")) {
    expect(fresh(), "it opens");
    expect(MoveFileW(path.c_str(), (path + L".b.mp4").c_str()), "rename while playing");
    pump(300);
    expect(DeleteFileW((path + L".b.mp4").c_str()), "delete while playing");
    pump(300);
    expect(p.state() == State::Playing, "goes on without its name");
    p.close(true);
    expect(GetFileAttributesW((path + L".b.mp4").c_str()) == INVALID_FILE_ATTRIBUTES, "gone once closed");
    CopyFileW(a.out.c_str(), path.c_str(), FALSE);
  }
  if (part(L"lost") && a.tracks) {
    expect(fresh(), "it opens");
    pump(500);
    test->lose_speaker = true;
    pump(300);
    const int64_t was = p.position_ms();
    const size_t shown = h.shown.size();
    pump(600);
    expect(p.position_ms() - was > 500 && h.shown.size() - shown > size_t(a.fps / 3), "pictures go on without a speaker");
    h.clear();
    expect(pump(1500, [&] { std::lock_guard l(h.mu); return h.sound.size() > 9600; }), "the sound comes back");
    pump(300);
    std::lock_guard l(h.mu);
    double worst = 0;
    for (const Heard::Shown& s : h.shown) worst = std::max(worst, std::fabs(double(s.clock - s.at)) / 1e4);
    std::printf("after a lost speaker: off by %.1f ms at most\n", worst);
    expect(worst < 60, "in step afterwards");
  }
  if (part(L"moved") && a.tracks) {
    expect(fresh(), "it opens");
    pump(500);
    test->other_speaker = true;
    expect(pump(1500, [&] { return !test->other_speaker; }), "another speaker is noticed");
    h.clear();
    expect(pump(500, [&] { std::lock_guard l(h.mu); return h.sound.size() > 4800; }), "and takes over at once");
    pump(300);
    std::lock_guard l(h.mu);
    double worst = 0;
    for (const Heard::Shown& s : h.shown) worst = std::max(worst, std::fabs(double(s.clock - s.at)) / 1e4);
    std::printf("after another speaker: off by %.1f ms at most\n", worst);
    expect(worst < 60, "in step on it");
  }
  if (part(L"again")) {  // as after a DELETE that did not work
    const int ms = a.seconds * 500;
    p.open(path, size, true, false);
    p.seek(ms);
    p.play(false);
    expect(pump(3000, [&] { return number(p.latest()) == frame_at(ms); }), "opens at the place asked for");
    expect(p.position_ms() == ms, "and stands there");
  }
  if (a.gap && part(L"gaps")) {
    expect(fresh(), "it opens");
    p.play(false);
    auto on = [&](int n, const char* what) {
      const bool ok = pump(1000, [&] { return number(p.latest()) == n; });
      if (!ok) std::printf("frame %d, not %d\n", number(p.latest()), n);
      expect(ok, what);
    };
    const int after = a.fps + 11 + a.gap;
    p.seek(after * 1000 / a.fps + 1);
    on(after, "the picture after a gap");
    p.step(-1);
    on(a.fps + 10, "back over the gap");
    p.step(-1);
    on(a.fps + 9, "and on back");
    p.step(1);
    on(a.fps + 10, "on again");
    p.step(1);
    on(after, "on over the gap");
    p.seek((a.fps + 11 + a.gap / 2) * 1000 / a.fps);
    on(a.fps + 10, "in the gap: the picture before it");
    p.seek(a.seconds * 1000 - 1);
    on((a.seconds - 1) * a.fps + 10, "past the last picture: that one");
  }
  if (part(L"rounds")) {
    auto memory = [] {
      PROCESS_MEMORY_COUNTERS_EX m{};
      GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
      return m.PrivateUsage / 1'000'000;
    };
    auto handles = [] {
      DWORD n = 0;
      GetProcessHandleCount(GetCurrentProcess(), &n);
      return n;
    };
    SIZE_T before = 0;
    DWORD held = 0;
    ULONGLONG slowest = 0;
    for (int i = 0; i < 100; ++i) {
      if (i == 30) before = memory(), held = handles();
      p.open(path, size, true, false);
      pump(i % 5 * 40);
      const ULONGLONG t = GetTickCount64();
      p.close(true);
      slowest = std::max(slowest, GetTickCount64() - t);
    }
    pump(500);
    std::printf("memory %zu MB, then %zu; handles %lu, then %lu; slowest close %llu ms\n", before, memory(), held, handles(),
                slowest);
    expect(memory() < before + 60 && handles() < held + 60, "nothing piles up");
    expect(slowest < 480, "closes in time");
  }
  if (part(L"loop")) {
    h.clear();
    p.open(path, {272, 156}, false, true);
    pump(std::min(a.seconds, 4) * 1000 + 1500);
    std::lock_guard l(h.mu);
    expect(h.sound.empty(), "no sound when told so");
    int starts = 0;
    for (const Heard::Shown& s : h.shown) starts += s.number == 0;
    expect(a.seconds > 4 || starts == 2, "starts over");
  }
  if (part(L"range") && a.seconds >= 4) {
    expect(fresh(), "it opens");
    p.set_range(1000, 2000);
    pump(100);
    const int first = a.fps - 1, behind = 2 * a.fps;  // pictures: a cut may fall just before its own
    auto at = [&] { p.latest(); return number(p.latest()); };
    expect(p.position_ms() >= 1000, "moved into the range");
    expect(pump(3000, [&] { return p.state() == State::Ended; }), "it ends with the range");
    std::printf("ended at %lld ms on picture %d\n", static_cast<long long>(p.position_ms()), at());
    expect(p.position_ms() >= 1950 && p.position_ms() <= 2000 && at() < behind && at() >= behind - 3, "on the range's last picture");
    h.clear();
    p.play(true);
    expect(pump(1500, [&] { return p.state() == State::Playing && p.position_ms() > 1100; }), "and starts at its beginning");
    pump(3000, [&] { return p.state() == State::Ended; });
    {
      std::lock_guard l(h.mu);
      bool in = !h.shown.empty();
      for (const Heard::Shown& s : h.shown) in = in && s.number >= first && s.number < behind;
      expect(in, "no picture from outside it");
    }
    p.seek(3500);
    pump(400);
    expect(at() < behind && at() >= behind - 2, "a place after it is its last picture");
    for (int i = 0; i < 3; ++i) p.step(1), pump(120);
    expect(at() < behind, "no step past it");
    p.seek(0);
    pump(400);
    expect(at() == first || at() == first + 1, "a place before it is its first picture");
    for (int i = 0; i < 3; ++i) p.step(-1), pump(150);
    expect(at() == first || at() == first + 1, "no step before it");
    // A handle being dragged: each place is shown.
    int good = 0;
    for (int ms = 1000; ms <= 1900; ms += 100) {
      p.set_range(ms, 2000);
      p.seek(ms);
      pump(250);
      good += std::abs(at() - ms * a.fps / 1000) <= 1;
    }
    expect(good == 10, "the picture at a handle");
    p.set_range(0, 0);
    p.seek(3000);
    pump(300);
    expect(std::abs(at() - 3 * a.fps) <= 1, "and without a range anywhere again");
  }
  if (part(L"end")) {
    expect(fresh(), "it opens");
    p.seek(a.seconds * 1000 - 600);
    expect(pump(3000, [&] { return p.state() == State::Ended; }), "it ends");
    p.latest();
    std::printf("ended at %lld ms on frame %d of %d\n", static_cast<long long>(p.position_ms()), number(p.latest()), last);
    expect(number(p.latest()) >= last - 1, "on the last picture");
    p.play(true);
    expect(pump(1500, [&] { return p.state() == State::Playing && number(p.latest()) > 2 && number(p.latest()) < a.fps; }),
           "and starts over");
    if (a.tracks) {
      const std::atomic<bool> stop{false};
      const std::vector<bool> quiet = javil::quiet_tracks(path, stop);
      expect(quiet == std::vector<bool>(size_t(a.tracks), false), "no quiet tracks in it");
    }
  }
  p.close(true);
  DestroyWindow(w);
  DeleteFileW(path.c_str());
  std::printf(bad ? "%d failed\n" : "all good\n", bad);
  return bad ? 1 : 0;
}

// Reads every picture of `path`: its number, by where the squares are once cropped and scaled, and when it starts.
struct Seen {
  int number;
  double ms, white;  // white: how bright a flash is, 0 to 255
};
HRESULT read_all(const std::wstring& path, const MakeArgs& a, javil::RectI part, Size size, std::vector<Seen>& out) {
  javil::ClipSource s;
  HR(s.open_video(path, {}, size));
  const double cell = std::min(a.w, a.h) / (kBits + 2), sx = double(size.w) / part.w(), sy = double(size.h) / part.h();
  javil::ClipFrame f;
  for (;;) {
    int64_t at = 0;
    bool got = false;
    const HRESULT hr = s.next_picture(0, f, at, got);
    HR(hr);
    if (hr == S_FALSE) return S_OK;
    if (!got) continue;
    if (f.w != size.w || f.h != size.h) return E_FAIL;
    auto bright = [&](double x, double y) {
      const int px = std::clamp(int((x - part.l) * sx), 0, f.w - 1), py = std::clamp(int((y - part.t) * sy), 0, f.h - 1);
      return double(f.px[size_t(py) * size_t(f.w) + size_t(px)] >> 8 & 255);
    };
    int n = 0;
    for (int b = 0; b < kBits; ++b)
      if (bright(cell * (b + 1.5), cell * 1.5) > 125) n |= 1 << b;
    out.push_back({n, double(at) / 10000, bright(part.l + part.w() * 0.5, part.t + part.h() * 0.9)});
  }
}

// A clip made with --noise, exported unscaled, against what was drawn: how far the lowest rows are off, up or down, and how
// different they and the very last ones are (0 to 255).
struct Edge {
  int rows = 99;
  double low = 255, last = 255;
  int colour = 99;  // the same for blue
};
Edge edge_of(const std::wstring& path, const MakeArgs& a, javil::RectI part, int first) {
  Edge edge;
  javil::ClipSource s;
  if (FAILED(s.open_video(path, {}, {part.w(), part.h()}))) return edge;
  javil::ClipFrame f;
  std::vector<uint8_t> px(size_t(a.w) * size_t(a.h) * 3 / 2);
  for (int k = 0; k <= 5; ++k) {
    int64_t at = 0;
    bool got = false;
    while (!got)
      if (s.next_picture(0, f, at, got) != S_OK) return edge;
  }
  draw(a, first + 5, px.data());
  noise(a, first + 5, px.data());
  auto off = [&](int from, int up, bool blue) {
    double sum = 0;
    int n = 0;
    for (int y = from; y < part.h() && y + up < part.h(); ++y)
      for (int x = 0; x < part.w(); x += 3, ++n) {
        // BT.709, 16 to 235. Blue and green together give the colour without the brightness.
        const int row = part.t + y + up, col = part.l + x;
        const uint8_t* uv = px.data() + size_t(a.w) * size_t(a.h) + size_t(row / 2) * size_t(a.w) + size_t(col / 2 * 2);
        const double l = (px[size_t(row) * size_t(a.w) + size_t(col)] - 16) * 1.1644, u = uv[0] - 128.0, v = uv[1] - 128.0;
        const double g = std::clamp(l - 0.2132 * u - 0.5329 * v, 0.0, 255.0), b = std::clamp(l + 2.1124 * u, 0.0, 255.0);
        const uint32_t now = f.px[size_t(y) * size_t(f.w) + size_t(x)];
        const double g2 = now >> 8 & 255, b2 = now & 255;
        sum += blue ? std::abs((b - g) - (b2 - g2)) : std::abs(g - g2);
      }
    return sum / std::max(n, 1);
  };
  double least = 255;
  for (int up = -12; up <= 12; ++up) {
    if (const double v = off(part.h() - 60, up, false); v < edge.low) edge.low = v, edge.rows = up;
    if (const double v = off(part.h() - 60, up, true); v < least) least = v, edge.colour = up;
  }
  edge.last = off(part.h() - 4, 0, false);
  return edge;
}

int save(const MakeArgs& a, int argc, wchar_t** argv) {
  int bad = 0;
  auto expect = [&](bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), ++bad;
  };
  const wchar_t* to = arg(argc, argv, L"--to");
  if (!to) return 2;
  javil::ClipEdit e;
  e.from_ms = number(argc, argv, L"--from", 0);
  e.to_ms = number(argc, argv, L"--until", 0);
  javil::RectI part{0, 0, a.w, a.h};
  if (const wchar_t* c = arg(argc, argv, L"--crop")) {
    if (swscanf_s(c, L"%d,%d,%d,%d", &part.l, &part.t, &part.r, &part.b) != 4) return 2;
    e.crop = part;
  }
  e.size = {part.w(), part.h()};
  if (const wchar_t* z = arg(argc, argv, L"--out-size"); z && swscanf_s(z, L"%dx%d", &e.size.w, &e.size.h) != 2) return 2;
  e.fps = number(argc, argv, L"--out-fps", 0);
  e.video_bps = number(argc, argv, L"--bps", 16'000'000);
  e.separate = !flag(argc, argv, L"--mix");
  e.strict = flag(argc, argv, L"--strict");
  e.on.assign(size_t(a.tracks), true);
  if (const wchar_t* t = arg(argc, argv, L"--ticks"))
    for (size_t i = 0; i < e.on.size() && i * 2 < std::wcslen(t); ++i) e.on[i] = t[i * 2] == L'1';
  const int stop_at = number(argc, argv, L"--stop", -1);
  std::atomic<bool> stop{stop_at == 0};
  int last = 0;
  bool rises = true;
  auto times = [] {
    FILETIME made, gone, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &made, &gone, &kernel, &user);
    return double((uint64_t(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime) +
                  (uint64_t(user.dwHighDateTime) << 32 | user.dwLowDateTime)) / 1e7;
  };
  const double cpu = times();
  const ULONGLONG t0 = GetTickCount64();
  const javil::ExportResult r = javil::export_clip(a.out, to, e, !flag(argc, argv, L"--cpu"), [&](int p) {
    rises = rises && p >= last && p <= 1000;
    last = p;
    if (stop_at >= 0 && p >= stop_at) stop = true;
  }, [&] { return stop.load(); });
  const double took = double(GetTickCount64() - t0) / 1000;
  const int64_t whole = int64_t(a.seconds) * 1000, to_ms = e.to_ms ? std::min(e.to_ms, whole) : whole, ms = to_ms - e.from_ms;
  std::printf("%s hr=%08lx %llu bytes in %.2f s, %.0f%% of one processor, %.2f Mbps\n", r.hardware ? "card" : "processor", r.hr,
              static_cast<unsigned long long>(r.bytes), took, 100 * (times() - cpu) / std::max(took, 0.001),
              double(r.bytes) * 8 / double(ms) / 1000);
  if (FAILED(r.card)) std::printf("the card failed with %08lx\n", r.card);
  expect(movable(a.out), "the original is free");
  if (stop_at >= 0) {
    expect(r.hr == E_ABORT && GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES, "stopped, and no file left");
    std::printf(bad ? "%d failed\n" : "all good\n", bad);
    return bad ? 1 : 0;
  }
  expect(SUCCEEDED(r.hr), "saved");
  if (FAILED(r.hr)) return 1;
  expect(rises && last >= 990, "progress");

  javil::ClipFacts f;
  expect(SUCCEEDED(javil::read_facts(to, f)), "facts");
  const int fps = e.fps && e.fps < a.fps ? e.fps : a.fps;
  const double frame = 1000.0 / a.fps;
  expect(f.w == e.size.w && f.h == e.size.h && (f.fps == fps || a.gap || a.hole_to), "size and frame rate");
  // The new clip starts where the picture on screen at --from does.
  auto made = [&](int n) { return a.has(n); };
  int first = int((double(e.from_ms) + 0.1) / frame);
  while (!made(first)) --first;
  // In a gap it starts one picture before the time asked for, by the clip's own rate.
  const double origin = std::max(first * frame, double(e.from_ms) - 1000.0 / (a.fps - a.gap));
  expect(std::abs(double(f.ms) - double(to_ms) + origin) <= std::max(1000.0 / fps, 22.0) + 1, "length");

  if (flag(argc, argv, L"--tail")) {
    std::vector<Seen> made_up;
    read_all(a.out, a, {0, 0, a.w, a.h}, {a.w, a.h}, made_up);
    for (size_t i = 8; i < std::min<size_t>(made_up.size(), 22); ++i)
      std::printf("  source %zu: number %d at %.2f\n", i, made_up[i].number, made_up[i].ms);
  }
  std::vector<Seen> seen;
  expect(SUCCEEDED(read_all(to, a, part, e.size, seen)), "pictures");
  std::vector<std::pair<int, double>> want;
  for (int n = first, slot = -1; n * frame < double(to_ms) - 0.1; ++n) {
    if (!made(n)) continue;
    const int step = int((n - first) * double(fps) / a.fps + 0.001);
    if (step == slot) continue;
    slot = step;
    want.push_back({n, std::max(0.0, n * frame - origin)});
  }
  int wrong = 0;
  double late = 0, white = 255;
  for (size_t i = 0; i < std::min(seen.size(), want.size()); ++i) {
    wrong += seen[i].number != want[i].first;
    late = std::max(late, std::abs(seen[i].ms - want[i].second));
    if (want[i].first % a.fps == 0) white = std::min(white, seen[i].white);
  }
  std::printf("pictures %zu of %zu, %d wrong, first %d (want %d), %.1f ms off at most, white %.0f\n", seen.size(), want.size(),
              wrong, seen.empty() ? -1 : seen[0].number, first, late, white);
  for (size_t i = want.size() > 2 ? want.size() - 2 : 0; i < seen.size() && flag(argc, argv, L"--tail"); ++i)
    std::printf("  %zu: number %d at %.2f\n", i, seen[i].number, seen[i].ms);
  const int cell = std::min(a.w, a.h) / (kBits + 2);
  const bool numbered = part.l <= cell && part.t <= cell && part.r >= a.w * 9 / 16;  // a crop may leave the squares out
  expect(seen.size() == want.size() && (wrong == 0 || !numbered), "the right pictures");
  expect(late < 1.5, "at the right times");
  expect(white > 240 || a.noise, "white stays white");
  if (a.noise && e.size.w == part.w() && e.size.h == part.h()) {
    for (const bool card : {true, false}) {
      javil::ClipDevice d;
      javil::ClipSource s;
      ComPtr<IMFMediaType> t;
      ComPtr<IMFSample> got;
      UINT32 w = 0, h = 0, w2 = 0, h2 = 0;
      int64_t at = 0;
      if (card) javil::make_clip_device(d);
      if (FAILED(s.open_frames(a.out, d.manager.Get()))) {
        expect(false, "its pictures");
        continue;
      }
      s.frame_type(&t);
      MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h);
      s.next_frame(got, at);
      t.Reset();
      s.frame_type(&t);
      MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w2, &h2);
      MFVideoArea area{};
      t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof area, nullptr);
      std::printf("%s decodes to %ux%u, then %ux%u, shown %ldx%ld\n", card ? "card" : "processor", w, h, w2, h2, area.Area.cx,
                  area.Area.cy);
    }
    const Edge own = edge_of(a.out, a, {0, 0, a.w, a.h}, 0);  // what the clip itself reads like
    std::printf("the original %.1f different\n", own.low);
    const Edge edge = edge_of(to, a, part, first);
    std::printf("lowest rows %d off, colour %d off, %.1f different, the last four %.1f\n", edge.rows, edge.colour, edge.low,
                edge.last);
    expect(edge.rows == 0 && std::abs(edge.colour) <= 1 && edge.last < edge.low * 2 + 4, "the picture's lower edge");
  }

  const javil::SoundPlan plan = javil::sound_plan(size_t(a.tracks), e.on, e.separate);
  expect(int(f.tracks.size()) == plan.count(), "sound tracks");
  std::vector<std::wstring> names;
  if (plan.count() > 1) {
    const auto all = javil::read_track_names(a.out);
    names.push_back(all[0]);
    for (int k : plan.after) names.push_back(all[size_t(k)]);
  }
  expect(javil::read_track_names(to) == names, "names");
  std::vector<double> want_moments;
  for (int i = 0; i < a.seconds; ++i)
    if (const double at = i * 1000 + 250; at >= origin && at < double(to_ms)) want_moments.push_back(at - origin);
  bool right = f.moments.size() == want_moments.size();
  for (size_t i = 0; right && i < want_moments.size(); ++i) right = std::abs(double(f.moments[i]) - want_moments[i]) <= 2;
  expect(right, "moments");
  std::printf("moments %zu\n", f.moments.size());
  if (plan.any) {
    javil::ClipSource s;
    expect(SUCCEEDED(s.open_sound(to)), "sound");
    javil::ClipTracks tracks(s);
    tracks.start(0);
    std::vector<std::vector<float>> heard(s.sounds());
    std::vector<const float*> run;
    for (int64_t left = ms * 48; left > 0; left -= 4800) {
      tracks.take(4800, run);
      for (size_t k = 0; k < run.size(); ++k)
        for (size_t i = 0; i < 4800; ++i) heard[k].push_back(run[k][i * 2]);
    }
    double off = 0;
    for (size_t k = 0; k < heard.size(); ++k) {
      // The beeps: where their loudness is greatest.
      for (int64_t second = e.from_ms / 1000 + 1; second * 1000 + 100 < to_ms; ++second) {
        const int64_t at = std::llround((double(second) * 1000 - origin) * 48);
        double best = 0;
        int64_t where = -99999;
        for (int64_t d = -960; d <= 960; d += 12)
          if (at + d >= 0)
            if (const double v = strength(heard[k], size_t(at + d), 960, 3000); v > best) best = v, where = d;
        off = std::max(off, std::abs(double(where)) / 48);
        expect(best > 0.03, "a beep");
      }
      // The tones between the beeps: only those of the ticked tracks.
      const int64_t quiet = (1000 - int64_t(origin) % 1000) % 1000 + 100;
      if (quiet + 400 < ms)
        for (int t = a.tracks == 1 ? 0 : 1; t < a.tracks; ++t) {
          const bool in = a.tracks <= 2 || (k == 0 ? e.on[size_t(t)] : plan.after[k - 1] == t);
          const double v = strength(heard[k], size_t(quiet * 48), 400 * 48, 400 * (t + 1));
          expect(in ? std::abs(v - 0.05) < 0.01 : v < 0.002, "the right tones");
        }
    }
    std::printf("sound %zu tracks, beeps %.2f ms off at most\n", heard.size(), off);
    expect(off <= 3, "beeps in their place");
  }
  std::printf(bad ? "%d failed\n" : "all good\n", bad);
  return bad ? 1 : 0;
}

int run(int argc, wchar_t** argv) {
  if (argc < 3) return 2;
  if (std::wcscmp(argv[1], L"make") == 0 || std::wcscmp(argv[1], L"check") == 0 ||
      std::wcscmp(argv[1], L"play") == 0 || std::wcscmp(argv[1], L"export") == 0) {
    MakeArgs a;
    a.out = argv[2];
    a.seconds = number(argc, argv, L"--seconds", a.seconds);
    if (const wchar_t* size = arg(argc, argv, L"--size"); size && swscanf_s(size, L"%dx%d", &a.w, &a.h) != 2) return 2;
    a.fps = number(argc, argv, L"--fps", a.fps);
    a.tracks = number(argc, argv, L"--tracks", a.tracks);
    a.gop = number(argc, argv, L"--gop", a.fps);
    a.rate = number(argc, argv, L"--rate", a.rate);
    a.quiet = number(argc, argv, L"--quiet", 0);
    a.gap = number(argc, argv, L"--gap", 0);
    a.noise = number(argc, argv, L"--noise", 0);
    if (const wchar_t* h = arg(argc, argv, L"--hole"); h && swscanf_s(h, L"%d,%d", &a.hole_from, &a.hole_to) != 2) return 2;
    if (flag(argc, argv, L"--mono")) a.channels = 1;
    if (a.seconds < 1 || a.fps < 1 || a.tracks < 0 || a.w < 64 || a.h < 64 || a.w % 2 || a.h % 2) return 2;
    if (argv[1][0] == L'm') return FAILED(make(a)) ? 1 : 0;
    if (argv[1][0] == L'e') return save(a, argc, argv);
    if (argv[1][0] == L'p') return play(a, arg(argc, argv, L"--only"));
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
