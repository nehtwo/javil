// javil_session_probe: session files from real streams of made-up pictures and tones, never the screen. Each picture shows
// its own number, each second begins with a short tone, and the seconds that stand for the desktop hum in another one; so
// the finished file tells which pictures and sounds got into it, and whether they are in step. Works in
// %TEMP%\javil-tests\session-probe\ and deletes it at the end. One line a check, `ok` or FAIL; exit code 0 when all are ok.
//   (nothing)     all of these but --recorder, each also alone: --whole, --cut (with everything that is cut), --steps (stopped at every
//                 step of the finish), --recorder (sessions as games come and go), --torn, --strange (too short, and what a repair must leave alone), --use, --trouble
//   --kill        20 processes killed while they write or finish, each file repaired
//   --full <GB>   one file of that size through the writer and through the repair (needs the room, deletes it)
//   --make <folder> <minutes> [<name>]   a finished session with a cut every 30 s or so, in <folder>\Example Game One, which stays
//   --same <new clip> <session> <from ms> <to ms>   a clip saved from that part of a session, against the session
#include <windows.h>

#include <d3d11_4.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "clips/clip_reader.h"
#include "clips/clip_tracks.h"
#include "core/fmp4.h"
#include "core/format.h"
#include "core/session_files.h"
#include "core/session_spans.h"
#include "recorder/video_parts.h"
#include "replay/ring_stream.h"
#include "replay/session_recorder.h"
#include "replay/session_writer.h"

using Microsoft::WRL::ComPtr;
using namespace javil;
using namespace javil::replay;

// encoder.cpp refers to the Compositor for Encoder::write and its frame pool; this probe calls neither.
namespace javil::video {
HRESULT Compositor::make_output_view(ID3D11Texture2D*, ID3D11VideoProcessorOutputView**) { return E_NOTIMPL; }
HRESULT Compositor::blit(ID3D11VideoProcessorOutputView*) { return E_NOTIMPL; }
}  // namespace javil::video

namespace {

constexpr int kW = 1280, kH = 720, kFps = 30, kTracks = 6;
constexpr double kPi = 3.14159265358979;
const std::vector<std::wstring> kNames{L"All sound", L"Microphone", L"Game", L"Voice, chat", L"Music", L"Other"};
const std::wstring kName = L"javil_2027-01-02_18-02-11 session.mp4";

std::atomic<int> g_bad{0};
bool expect(bool ok, const char* what) {
  std::printf("%s %s\n", what, ok ? "ok" : "FAIL");
  std::fflush(stdout);
  if (!ok) ++g_bad;
  return ok;
}
#define HR(x)                                                                                            \
  do {                                                                                                   \
    if (const HRESULT hr_ = (x); FAILED(hr_)) {                                                          \
      std::printf("%s line %d: 0x%08lx FAIL\n", #x, __LINE__, static_cast<unsigned long>(hr_));          \
      ++g_bad;                                                                                           \
      return hr_;                                                                                        \
    }                                                                                                    \
  } while (0)

// --- The stream --------------------------------------------------------------------------------------------------

struct Fragment {
  std::vector<uint8_t> bytes;
  std::vector<TrackStart> starts;
  std::vector<uint64_t> lengths;
  uint64_t offset = 0;
  int64_t from = 0, to = 0;  // ms, of all its tracks together
};
struct Stream {
  std::vector<uint8_t> header;
  std::vector<Fragment> fragments;
};
using Stretch = std::pair<int, int>;  // seconds, from and up to

std::vector<uint8_t> read_all(const std::wstring& path) {
  std::vector<uint8_t> b;
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
  LARGE_INTEGER n{};
  if (h == INVALID_HANDLE_VALUE) return b;
  if (GetFileSizeEx(h, &n)) b.resize(size_t(n.QuadPart));
  DWORD got = 0;
  if (!ReadFile(h, b.data(), DWORD(b.size()), &got, nullptr) || got != b.size()) b.clear();
  CloseHandle(h);
  return b;
}

HRESULT make_stream(const std::wstring& dir, int seconds, const std::vector<Stretch>& desktop, Stream& out) {
  video::Gpu gpu;
  HR(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                       nullptr, 0, D3D11_SDK_VERSION, &gpu.device, nullptr, &gpu.context));
  ComPtr<ID3D10Multithread> mt;
  if (SUCCEEDED(gpu.context.As(&mt))) mt->SetMultithreadProtected(TRUE);
  D3D11_TEXTURE2D_DESC td{UINT(kW), UINT(kH), 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
  std::vector<ComPtr<ID3D11Texture2D>> pool(8);
  for (auto& t : pool) HR(gpu.device->CreateTexture2D(&td, nullptr, &t));
  ComPtr<RingStream> ring;
  HR(create_ring_stream(dir + L"\\ring", 100'000, 10, 0, ring));
  std::vector<Fragment> tapped;
  ring->set_tap([&](const std::vector<uint8_t>& header, const RingFragment& f) {
    out.header = header;
    tapped.push_back({{f.data, f.data + f.size}, f.starts, f.lengths, f.offset});
  });
  video::Encoder enc;
  video::EncoderTarget target;
  target.fragmented = ring.Get();
  video::EncoderOptions opt;
  opt.allow_software = false;
  opt.gop_seconds = 1;
  bool stepped = false;
  const EncodeChoice want{{kW, kH}, kFps, 15};
  HR(enc.open(gpu, target, want.out, want, kTracks, opt, stepped));
  std::vector<uint8_t> px(size_t(kW) * kH * 3 / 2, 128);
  std::vector<float> sound(size_t(1600) * 2);
  const auto wait_for_encoder = [&](uint64_t most_waiting) {
    for (int waited = 0; waited < 20'000; ++waited) {
      MF_SINK_WRITER_STATISTICS st{sizeof st};
      if (FAILED(enc.writer()->GetStatistics(0, &st)) || st.qwNumSamplesReceived - st.qwNumSamplesEncoded <= most_waiting) return;
      Sleep(1);
    }
  };
  for (int f = 0; f < seconds * kFps; ++f) {
    wait_for_encoder(4);  // it still reads the pool's pictures until then
    for (int y = 0; y < kH; ++y)  // 12 bits, 4 a row
      for (int x = 0; x < kW; x += 320) {
        const int bit = y / 240 * 4 + x / 320;
        const uint8_t v = f >> bit & 1 ? 225 : 20;
        for (int i = 0; i < 320; ++i) px[size_t(y) * kW + size_t(x + i)] = uint8_t(v + ((i * 7 + y * 13 + f * 5) & 7));
      }
    ID3D11Texture2D* tex = pool[size_t(f) % pool.size()].Get();
    gpu.context->UpdateSubresource(tex, 0, nullptr, px.data(), kW, 0);
    ComPtr<IMFMediaBuffer> buf;
    HR(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), tex, 0, FALSE, &buf));
    ComPtr<IMF2DBuffer> b2;
    DWORD n = 0;
    if (SUCCEEDED(buf.As(&b2))) b2->GetContiguousLength(&n);
    buf->SetCurrentLength(n);
    ComPtr<IMFSample> s;
    HR(MFCreateSample(&s));
    s->AddBuffer(buf.Get());
    s->SetSampleTime(LONGLONG(f) * 10'000'000 / kFps);
    s->SetSampleDuration(10'000'000 / kFps);
    HR(enc.writer()->WriteSample(0, s.Get()));
    bool hum = false;
    for (const Stretch& d : desktop) hum = hum || (f >= d.first * kFps && f < d.second * kFps);
    for (int t = 0; t < kTracks; ++t) {
      for (int i = 0; i < 1600; ++i) {
        const double at = f % kFps * 1600 + i;
        const double v = hum ? 0.2 * std::sin(2 * kPi * 3000 * at / 48000)
                             : at < 4800 ? 0.1 * (t + 1) * std::sin(2 * kPi * 1000 * at / 48000) : 0;
        sound[size_t(i) * 2] = sound[size_t(i) * 2 + 1] = float(v);
      }
      HR(enc.write_audio(size_t(t), int64_t(f) * 1600, sound));
    }
  }
  wait_for_encoder(0);
  enc.abandon();
  HR(ring->error());
  const Snapshot snap = ring->begin_save();
  expect(!tapped.empty() && out.header == read_all(snap.header_path), "the tap's header");
  const auto scales = fmp4::track_timescales(out.header.data(), out.header.size());
  std::vector<uint8_t> disk, taps;
  for (const std::wstring& p : snap.piece_paths) {
    const std::vector<uint8_t> b = read_all(p);
    disk.insert(disk.end(), b.begin(), b.end());
  }
  bool places = true;
  for (Fragment& x : tapped) {
    places = places && x.offset == out.header.size() + taps.size() && (taps.empty() || x.starts.size() == size_t(kTracks) + 1);
    taps.insert(taps.end(), x.bytes.begin(), x.bytes.end());
    x.from = INT64_MAX;
    for (size_t i = 0; i < x.starts.size(); ++i)
      if (x.lengths[i]) {
        const uint64_t scale = scales.at(x.starts[i].track_id), end = x.starts[i].start + x.lengths[i];
        x.from = std::min(x.from, int64_t(x.starts[i].start * 1000 / scale));
        x.to = std::max(x.to, int64_t((end * 1000 + scale - 1) / scale));
      }
  }
  expect(places && taps == disk, "the tap's fragments");
  out.fragments = std::move(tapped);
  ring->end_save();
  ring->delete_all();
  RemoveDirectoryW((dir + L"\\ring").c_str());
  return out.fragments.empty() ? E_UNEXPECTED : S_OK;
}

// Which fragments are all outside the desktop's seconds, and where a part begins.
std::vector<std::pair<const Fragment*, bool>> pick(const Stream& s, const std::vector<Stretch>& desktop, int64_t until = INT64_MAX) {
  GameSpans spans;
  spans.open(1, 0);
  for (const Stretch& d : desktop) {
    spans.close(d.first * 1000);
    spans.open(1, d.second * 1000);
  }
  spans.known_until(INT64_MAX / 2);
  std::vector<std::pair<const Fragment*, bool>> out;
  int part = 0;
  for (const Fragment& f : s.fragments) {
    const Verdict v = spans.judge(f.from, f.to);
    if (v.fate != Fate::Keep || f.to > until) continue;
    out.push_back({&f, v.span != part});
    part = v.span;
  }
  return out;
}

// --- The finished file -------------------------------------------------------------------------------------------

struct Seen {
  HRESULT hr = E_FAIL;
  ClipFacts facts;
  std::vector<std::pair<double, int>> pictures;  // when (ms) and which
  std::vector<std::vector<double>> tones;        // a track: when each begins, ms
  std::vector<double> loudest;
  double hum = 0;  // how loud the desktop's tone is at most
};
int number_in(const ClipFrame& f) {
  int n = 0;
  for (int bit = 0; bit < 12; ++bit) {
    const size_t x = size_t(f.w * (bit % 4 * 2 + 1) / 8), y = size_t(f.h * (bit / 4 * 2 + 1) / 6);
    if ((f.px[y * size_t(f.w) + x] >> 8 & 255) > 120) n |= 1 << bit;
  }
  return n;
}
const ClipDevice& card() {
  static const ClipDevice d = [] {
    ClipDevice x;
    make_clip_device(x);
    return x;
  }();
  return d;
}
// `tracks`: the sound of that many is read.
Seen look(const std::wstring& path, int tracks = 1, double from_ms = 0, double to_ms = 1e12) {
  Seen seen;
  if (FAILED(seen.hr = read_facts(path, seen.facts))) return seen;
  const int64_t from = int64_t(from_ms * 10'000), to = int64_t(to_ms * 10'000);
  ClipSource v;
  if (FAILED(seen.hr = v.open_video(path, card(), {160, 90}))) return seen;
  if (from > 0) v.seek(from);
  for (ClipFrame f;;) {
    int64_t at = 0;
    bool got = false;
    seen.hr = v.next_picture(from, f, at, got);
    if (seen.hr != S_OK || at > to) break;
    if (got) seen.pictures.push_back({double(at) / 10'000, number_in(f)});
  }
  if (FAILED(seen.hr)) return seen;
  seen.tones.resize(size_t(tracks));
  seen.loudest.resize(size_t(tracks));
  // The sound as the player and an export get it.
  ClipSource source;
  if (FAILED(seen.hr = source.open_sound(path))) return seen;
  ClipTracks feed(source);
  if (FAILED(seen.hr = feed.start(from))) return seen;
  const int64_t first = feed.at(), last = std::min(frames_of(to), seen.facts.ms * 48);
  std::vector<std::vector<float>> sound(static_cast<size_t>(tracks));
  for (std::vector<const float*> piece; feed.at() < last;) {
    const size_t n = size_t(std::min<int64_t>(last - feed.at(), 4800));
    if (FAILED(seen.hr = feed.take(n, piece))) return seen;
    for (size_t k = 0; k < sound.size() && k < piece.size(); ++k) sound[k].insert(sound[k].end(), piece[k], piece[k] + n * 2);
  }
  for (size_t k = 0; k < sound.size(); ++k) {
    const std::vector<float>& all = sound[k];
    const double louder = 0.02 * double(k + 1);
    size_t quiet = 48000;
    for (size_t i = 0; i < all.size() / 2; ++i) {
      const double x = std::fabs(all[i * 2]);
      seen.loudest[k] = std::max(seen.loudest[k], x);
      if (x < louder) {
        ++quiet;
        continue;
      }
      if (quiet > 9600) seen.tones[k].push_back(double(first + int64_t(i)) / 48);
      quiet = 0;
    }
    for (size_t i = 0; i + 960 <= all.size() / 2; i += 480) {
      double re = 0, im = 0;
      for (size_t j = 0; j < 960; ++j) {
        const double p = 2 * kPi * 3000 * double(j) / 48000;
        re += all[(i + j) * 2] * std::cos(p), im += all[(i + j) * 2] * std::sin(p);
      }
      seen.hum = std::max(seen.hum, 2 * std::sqrt(re * re + im * im) / 960);
    }
  }
  return seen;
}
// The pictures run on one by one at their times, but for `cuts` jumps, and none is from the desktop.
bool pictures_right(const Seen& s, const std::vector<Stretch>& desktop, int cuts) {
  int jumps = 0;
  for (size_t i = 0; i < s.pictures.size(); ++i) {
    const auto& [at, n] = s.pictures[i];
    for (const Stretch& d : desktop)
      if (n >= d.first * kFps && n < d.second * kFps) return false;
    if (i == 0) continue;
    if (std::fabs(at - s.pictures[i - 1].first - 1000.0 / kFps) > 1) return false;
    jumps += n != s.pictures[i - 1].second + 1;
  }
  return !s.pictures.empty() && jumps == cuts;
}
// The farthest any tone begins from the picture that begins its second; 1000 when one is missing. A tone in the first
// blocks of sound after a start may be that much off: AAC mixes each block with the one before it.
double out_of_step(const Seen& s, const std::vector<Stretch>& humming = {}) {
  double worst = 0;
  std::vector<std::pair<double, double>> seconds;  // and how far off its tone may be
  size_t tones = 0;
  for (size_t i = 0; i < s.pictures.size(); ++i) {
    const auto& [at, n] = s.pictures[i];
    const bool start = i == 0 || n != s.pictures[i - 1].second + 1;
    if (n % kFps != 0) continue;
    seconds.push_back({at, start ? 2048 / 48.0 : 0});
    bool hum = false;
    for (const Stretch& h : humming) hum = hum || (n > h.first * kFps && n <= h.second * kFps);
    tones += !hum;
  }
  for (const auto& track : s.tones) {
    size_t heard = 0;
    for (const double t : track) {
      double near_by = 1000;
      for (const auto& [at, late] : seconds) near_by = std::min(near_by, std::max(std::fabs(t - at) - late, 0.0));
      if (near_by >= 3) std::printf("a tone at %.2f ms is %.2f ms off\n", t, near_by);
      worst = std::max(worst, near_by);
      ++heard;
    }
    if (heard + 1 < tones) return 1000;
  }
  return worst;
}

// --- Folders -----------------------------------------------------------------------------------------------------

std::wstring probe_dir() {
  wchar_t base[MAX_PATH];
  const DWORD n = GetTempPathW(MAX_PATH, base);
  const std::wstring dir = std::wstring(base, n) + L"javil-tests";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\session-probe";
}
void empty_dir(const std::wstring& dir) {  // the probe's own
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    const std::wstring name = fd.cFileName, path = dir + L"\\" + name;
    if (name == L"." || name == L"..") continue;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(path.c_str());
    else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) empty_dir(path), RemoveDirectoryW(path.c_str());
    else DeleteFileW(path.c_str());
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}
bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
int files_in(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  int n = 0;
  if (h == INVALID_HANDLE_VALUE) return 0;
  do n += !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
  while (FindNextFileW(h, &fd));
  FindClose(h);
  return n;
}
uint64_t size_of(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA a{};
  return GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) ? uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow : 0;
}
void cut_file(const std::wstring& path, uint64_t to) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  LARGE_INTEGER at;
  at.QuadPart = LONGLONG(to);
  if (!SetFilePointerEx(h, at, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) expect(false, "cut a file");
  CloseHandle(h);
}
void put_bytes(const std::wstring& path, const void* p, size_t n) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  DWORD done = 0;
  if (!WriteFile(h, p, DWORD(n), &done, nullptr)) expect(false, "write a file");
  CloseHandle(h);
}
// finish_sessions, which does nothing while another process is at it: probes that run side by side take turns.
int finish_all(const std::vector<std::wstring>& roots) {
  static const HANDLE turn = CreateMutexW(nullptr, FALSE, L"Local\\javil-session-probe");
  WaitForSingleObject(turn, INFINITE);
  const int failed = finish_sessions(roots);
  ReleaseMutex(turn);
  return failed;
}
// A new folder for a game in a new root.
struct Place {
  std::wstring root, game, file, part, marks;
  explicit Place(const wchar_t* name) : root(probe_dir() + L"\\" + name), game(root + L"\\Game") {
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(game.c_str(), nullptr);
    file = game + L"\\" + kName, part = file + L".part", marks = file + L".marks";
  }
};
bool push_all(SessionWriter& w, const std::vector<std::pair<const Fragment*, bool>>& what) {
  for (const auto& [f, new_part] : what) {
    SessionFragment s{f->bytes, f->starts, f->offset, new_part};
    while (w.queued() + s.bytes.size() > kSessionQueueBytes) Sleep(1);  // faster than any game
    if (!w.push(std::move(s))) return false;
  }
  return true;
}
// What a crash leaves after all of this was written.
void leave_part(const Place& p, const Stream& s, const std::vector<std::pair<const Fragment*, bool>>& what) {
  SessionWriter w;
  if (!expect(SUCCEEDED(w.open(p.file, s.header, kNames)), "open")) return;
  w.mark(5000);
  push_all(w, what);
}

// --- The checks --------------------------------------------------------------------------------------------------

void check_whole(const Stream& s) {
  const Place p(L"whole");
  SessionWriter w;
  expect(SUCCEEDED(w.open(p.file, s.header, {L"Early"})), "opened");
  w.mark(5000);
  const auto all = pick(s, {});
  expect(push_all(w, all), "every fragment taken");
  w.tracks(kNames);
  w.mark(61'000);
  w.mark(3'600'000);  // never written that far
  const ULONGLONG t = GetTickCount64();
  const auto d = w.finish();
  std::printf("finished in %llu ms: %lld ms, %llu bytes\n", GetTickCount64() - t, d.ms, d.bytes);
  expect(SUCCEEDED(d.hr) && d.path == p.file && files_in(p.game) == 1 && size_of(p.file) == d.bytes, "one file, with its own name");
  const Seen seen = look(p.file, kTracks);
  expect(SUCCEEDED(seen.hr) && seen.facts.tracks == kNames && seen.facts.fps == kFps && std::llabs(seen.facts.ms - d.ms) < 60, "facts");
  expect(seen.facts.moments == std::vector<int64_t>{5000, 61'000}, "marks");
  expect(pictures_right(seen, {}, 0) && std::llabs(int64_t(seen.pictures.size()) * 1000 / kFps - d.ms) < 40, "every picture at its time");
  expect(out_of_step(seen, {{30, 70}}) < 3, "every sound track in step");
  bool order = seen.loudest.size() == size_t(kTracks);
  for (size_t k = 1; order && k < seen.loudest.size(); ++k) order = seen.loudest[k] > 0.08 * double(k + 1);
  expect(order, "sound tracks in order");
  std::mt19937 rnd(7);
  int wrong = 0;
  for (int i = 0; i < 100; ++i) {
    const int64_t ms = int64_t(rnd() % uint32_t(d.ms - 50));
    ClipFrame f;
    if (FAILED(read_picture(p.file, ms, card(), {160, 90}, f)) || std::abs(number_in(f) - int(ms * kFps / 1000)) > (ms * kFps % 1000 < 5 ? 1 : 0)) ++wrong;
  }
  std::printf("100 jumps, %d wrong\n", wrong);
  expect(wrong == 0, "jumps");
  const auto found = find_sessions(p.root);
  expect(found.size() == 1 && found[0].bytes == d.bytes, "found as a session");
  expect(delete_session(p.file, p.root) && files_in(p.game) == 0, "and deleted as one");
}

void check_cut(const Stream& s, const std::vector<Stretch>& desktop) {
  const Place p(L"cut");
  SessionWriter w;
  w.open(p.file, s.header, kNames);
  push_all(w, pick(s, desktop));
  const int64_t back = desktop[0].second * 1000;
  w.mark(desktop[0].first * 1000 + 9000);  // in the desktop
  w.mark(back + 20'000);
  const auto d = w.finish();
  const Seen seen = look(p.file, kTracks);
  const double off = SUCCEEDED(seen.hr) ? out_of_step(seen) : 1000;
  std::printf("cut: %lld ms, sound at most %.2f ms off, the desktop's tone %.4f\n", d.ms, off, seen.hum);
  expect(SUCCEEDED(d.hr) && pictures_right(seen, desktop, 1), "the cut's pictures");
  expect(off < 3, "the cut's sound in step");
  expect(seen.hum < 0.01, "nothing of the desktop heard");
  int there_ms = -1;
  for (const auto& [at, n] : seen.pictures)
    if (n == (back + 20'000) * kFps / 1000) there_ms = int(std::lround(at));
  expect(seen.facts.moments.size() == 1 && std::llabs(seen.facts.moments[0] - there_ms) <= 1, "the mark after the cut at its picture");
}

void check_steps(const Stream& s, const std::vector<Stretch>& desktop) {
  const auto kept = pick(s, desktop);
  Seen good;
  for (int step = -1; step <= int(FinishStep::Notes); ++step) {
    const Place p((L"step" + std::to_wstring(step + 1)).c_str());
    leave_part(p, s, kept);
    if (step < 0) {
      expect(SUCCEEDED(look(p.part).hr), "the unfinished file plays");
    } else {
      const HRESULT hr = repair_session(p.part, p.root, [&](FinishStep at) { return int(at) != step; });
      const bool last = step == int(FinishStep::Notes);
      expect(hr == (last ? S_OK : E_ABORT), "stopped");
    }
    const int left = finish_all({p.root});
    const Seen seen = look(p.file);
    if (step < 0) good = seen;
    std::printf("stopped after step %d: %lld ms, %zu pictures\n", step, seen.facts.ms, seen.pictures.size());
    expect(left == 0 && files_in(p.game) == 1 && SUCCEEDED(seen.hr) && seen.facts.ms == good.facts.ms && seen.facts.tracks == kNames &&
               seen.facts.moments == std::vector<int64_t>{5000} && seen.pictures == good.pictures && pictures_right(seen, desktop, 1) &&
               out_of_step(seen) < 3 && find_sessions(p.root).size() == 1,
           "repaired");
    if (step == 0) std::printf("sound at most %.2f ms off\n", out_of_step(seen));
    empty_dir(p.root);
  }
}

void check_torn(const Stream& s, const std::vector<Stretch>& humming) {
  const auto all = pick(s, {});
  const int64_t last = all.back().first->to - all.back().first->from;
  for (const bool in_index : {false, true}) {
    const Place p(in_index ? L"torn-index" : L"torn");
    leave_part(p, s, all);
    if (in_index) repair_session(p.part, p.root, [](FinishStep) { return false; });
    cut_file(p.part, size_of(p.part) - (in_index ? 1000 : all.back().first->bytes.size() / 2));
    expect(SUCCEEDED(repair_session(p.part, p.root)), "repaired");
    const Seen seen = look(p.file);
    std::printf("torn%s: %lld of %lld ms\n", in_index ? " in the index" : "", seen.facts.ms, all.back().first->to);
    expect(pictures_right(seen, {}, 0) && out_of_step(seen, humming) < 3 && seen.facts.ms >= all.back().first->to - (in_index ? 60 : last + 60), "at most one fragment shorter");
  }
}

void check_short_and_strange(const Stream& s) {
  const Place p(L"short");
  {
    SessionWriter w;
    w.open(p.file, s.header, kNames);
    push_all(w, pick(s, {}, 50'000));
    const auto d = w.finish();
    expect(SUCCEEDED(d.hr) && d.path.empty() && d.ms < 50'001 && files_in(p.game) == 0, "under a minute: nothing left");
  }
  leave_part(p, s, pick(s, {}, 50'000));
  expect(SUCCEEDED(repair_session(p.part, p.root)) && files_in(p.game) == 0, "nor after a crash");
  for (const size_t n : {size_t(0), size_t(20), s.header.size() / 2, s.header.size()}) {
    put_bytes(p.part, s.header.data(), n);
    put_bytes(p.marks, "tracks\n", 7);
    expect(finish_all({p.root}) == 0 && files_in(p.game) == 0, "a start without a picture: deleted");
  }
  // What only looks like one stays as it is.
  const char text[] = "my own notes, which are not a video";
  const Place other(L"strange");
  CreateDirectoryW((other.game + L"\\Deeper").c_str(), nullptr);
  const std::vector<std::wstring> kept{other.part, other.root + L"\\" + kName + L".part", other.game + L"\\Deeper\\" + kName + L".part",
                                       other.game + L"\\film.mp4.part", other.game + L"\\javil_2027-01-02_18-02-11 replay.mp4.part"};
  for (const std::wstring& k : kept) put_bytes(k, k == other.part ? text : reinterpret_cast<const char*>(s.header.data()), sizeof text - 1);
  const std::wstring linked = other.root + L"\\Linked", away = probe_dir() + L"\\away";
  CreateDirectoryW(away.c_str(), nullptr);
  put_bytes(away + L"\\" + kName + L".part", "", 0);
  if (_wsystem((L"mklink /J \"" + linked + L"\" \"" + away + L"\" >nul").c_str()) != 0) expect(false, "make a link");
  finish_all({other.root});
  for (const std::wstring& k : kept) repair_session(k, other.root);
  repair_session(linked + L"\\" + kName + L".part", other.root);
  bool same = there(away + L"\\" + kName + L".part");
  for (const std::wstring& k : kept) same = same && size_of(k) == sizeof text - 1;
  expect(same, "look-alikes left alone");
}

void check_in_use(const Stream& s) {
  const Place p(L"in-use");
  const auto all = pick(s, {});
  SessionWriter w;
  w.open(p.file, s.header, kNames);
  push_all(w, {all.begin(), all.begin() + ptrdiff_t(all.size() / 2)});
  finish_all({p.root});
  expect(there(p.part) && there(p.marks), "one being written is left alone");
  push_all(w, {all.begin() + ptrdiff_t(all.size() / 2), all.end()});
  std::atomic<bool> stop{false};
  std::atomic<int> looked{0};
  std::thread other([&] {
    while (!stop) finish_all({p.root}), ++looked;
  });
  const auto d = w.finish();
  while (looked < 3) Sleep(1);
  stop = true;
  other.join();
  const Seen seen = look(p.file);
  expect(SUCCEEDED(d.hr) && d.path == p.file && files_in(p.game) == 1 && pictures_right(seen, {}, 0) && seen.facts.tracks == kNames,
         "finished while another process looks for work");
  // The name is taken by then.
  SessionWriter again;
  const std::wstring second = p.game + L"\\javil_2027-01-02_18-02-11 session_2.mp4";
  again.open(p.file, s.header, kNames);
  push_all(again, all);
  const auto e = again.finish();
  expect(SUCCEEDED(e.hr) && e.path == second && session_start(L"javil_2027-01-02_18-02-11 session_2.mp4") && find_sessions(p.root).size() == 2,
         "a name that is taken gets a number");
}

void check_trouble(const Stream& s) {
  const auto all = pick(s, {});
  SessionWriter nowhere;
  expect(FAILED(nowhere.open(probe_dir() + L"\\missing\\Game\\" + kName, s.header, kNames)), "no folder: open fails");
  {
    const Place p(L"slow");
    std::atomic<bool> held{false};
    std::atomic<int> written{0};
    SessionWriter w([&] {
      ++written;
      while (held) Sleep(1);
    });
    w.open(p.file, s.header, kNames);
    std::vector<std::pair<const Fragment*, bool>> minute;
    for (const auto& f : all)
      if (f.first->to < 65'000) minute.push_back(f);
    push_all(w, minute);
    while (w.queued() > 0) Sleep(1);
    held = true;
    size_t taken = minute.size();
    double slowest = 0;
    LARGE_INTEGER hz, a, b;
    QueryPerformanceFrequency(&hz);
    Fragment large = *all[taken].first;  // the same over and over: only how much is waiting counts
    bool ok = true;
    int pushed = 0;
    while (ok && pushed < 100'000) {
      SessionFragment f{large.bytes, large.starts, large.offset, false};
      QueryPerformanceCounter(&a);
      ok = w.push(std::move(f));
      QueryPerformanceCounter(&b);
      slowest = std::max(slowest, double(b.QuadPart - a.QuadPart) * 1000 / double(hz.QuadPart));
      ++pushed;
    }
    std::printf("a held drive: refused after %d fragments, the slowest push %.2f ms\n", pushed, slowest);
    expect(!ok && slowest < 20 && uint64_t(pushed) * large.bytes.size() > kSessionQueueBytes, "too much waiting is refused at once");
    held = false;
    while (w.queued() > 0) Sleep(1);
    expect(!w.push({large.bytes, large.starts, large.offset, false}), "and so is all after it");
    const auto d = w.finish();
    expect(SUCCEEDED(d.hr) && SUCCEEDED(look(d.path).hr), "what was taken is finished");
  }
  const Place p(L"broken");
  SessionWriter w;
  w.open(p.file, s.header, kNames);
  size_t i = 0;
  for (; i < all.size() && all[i].first->to < 65'000; ++i) w.push({all[i].first->bytes, all[i].first->starts, all[i].first->offset, false});
  while (w.queued() > 0) Sleep(1);
  const HANDLE h = CreateFileW(p.part.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  OVERLAPPED far_off{};
  far_off.Offset = DWORD(size_of(p.part) + all[i].first->bytes.size() + 10);  // in the second one from here
  expect(LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &far_off) != FALSE, "a place that can't be written");
  bool ok = true;
  for (size_t k = i; ok && k < all.size(); ++k, Sleep(5)) ok = w.push({all[k].first->bytes, all[k].first->starts, all[k].first->offset, false});
  expect(!ok && FAILED(w.error()), "a failed write ends it");
  CloseHandle(h);
  const auto d = w.finish();
  const Seen seen = look(p.file);
  expect(SUCCEEDED(d.hr) && pictures_right(seen, {}, 0) && std::llabs(seen.facts.ms - all[i].first->to) < 100, "what was written before is whole");
}

// --- Sessions as games come and go ---------------------------------------------------------------------------------

// Replay as it would tell a recorder about `s`: what is filmed changes at the given times, in ms.
struct Show {
  const Stream& s;
  SessionRecorder& r;
  size_t next = 0;
  // Up to `ms` in the stream; `known`: what was filmed is settled up to there.
  void until(int64_t ms) {
    for (; next < s.fragments.size() && s.fragments[next].to <= ms; ++next) {
      const Fragment& f = s.fragments[next];
      r.fragment(s.header, {f.bytes.data(), f.bytes.size(), f.offset, f.starts, f.lengths});
      r.known_until(f.to - kSpanMarginMs);
      if (next % 8 == 0) Sleep(5);  // no game is this fast
    }
    r.known_until(ms - kSpanMarginMs);
  }
  void game(uint32_t pid, const wchar_t* folder, int64_t at) { r.game(pid, folder, at + kSpanMarginMs); }
  void left(int64_t at) { r.left(at - kSpanMarginMs); }
};
struct Told {
  std::mutex mu;
  std::vector<std::pair<uint32_t, SessionEnd>> stopped;
  std::vector<bool> on;
  size_t stops() {
    std::lock_guard lock(mu);
    return stopped.size();
  }
};
SessionRecorder::Setup setup_for(const std::wstring& root, Told& told, std::function<uint64_t()> limit = [] { return uint64_t(1) << 50; }) {
  SessionRecorder::Setup x;
  x.root = root;
  x.limit = std::move(limit);
  x.check_ms = 100;
  x.on_recording = [&told](bool on) {
    std::lock_guard lock(told.mu);
    told.on.push_back(on);
  };
  x.on_stopped = [&told](uint32_t pid, SessionEnd why) {
    std::lock_guard lock(told.mu);
    told.stopped.push_back({pid, why});
  };
  return x;
}
std::wstring new_root(const wchar_t* name) { return probe_dir() + L"\\" + name; }
std::vector<std::wstring> made(const std::wstring& root, const wchar_t* game) {
  std::vector<std::wstring> v;
  for (const SessionFile& f : find_sessions(root))
    if (f.game == game) v.push_back(f.path);
  std::sort(v.begin(), v.end());
  return v;
}
bool wait_for_stop(Told& told, size_t n) {
  for (int i = 0; i < 300 && told.stops() < n; ++i) Sleep(10);
  return told.stops() == n;
}
int64_t picture_ms(const Seen& s, size_t i) { return s.pictures.empty() ? -1 : int64_t(s.pictures[i].second) * 1000 / kFps; }

// `s` is 136 s long, as far as the pictures' numbers go, and hums like the desktop from 62 to 70.
void check_comings_and_goings(const Stream& s, const std::vector<Stretch>& desktop) {
  {
    const std::wstring root = new_root(L"back");
    Told told;
    SessionRecorder r(setup_for(root, told));
    Show show{s, r};
    r.tracks(kNames);
    r.game(7, L"Game A", 0);
    r.mark(5000);
    show.until(62'000);
    show.left(62'000);
    r.mark(65'000);
    show.until(70'000);
    show.game(7, L"Game A", 70'000);
    r.mark(80'000);
    show.until(136'000);
    r.stop();
    r.finish();
    const auto files = made(root, L"Game A");
    expect(files.size() == 1 && files_in(root + L"\\Game A") == 1, "back from the desktop: one file");
    const Seen seen = files.empty() ? Seen{} : look(files[0], kTracks);
    expect(pictures_right(seen, desktop, 1) && seen.hum < 0.01 && out_of_step(seen) < 3, "no desktop in it, and in step");
    expect(seen.facts.tracks == kNames && seen.facts.moments.size() == 2 && seen.facts.moments[0] == 5000, "names and the marks of the game");
    int64_t at = -1;
    for (const auto& [ms, n] : seen.pictures)
      if (n == 80 * kFps) at = std::lround(ms);
    expect(seen.facts.moments.size() == 2 && std::llabs(seen.facts.moments[1] - at) <= 1, "the second part's mark at its picture");
    expect(told.on == std::vector<bool>{true, false} && told.stops() == 0, "told on and off");
  }
  {
    const std::wstring root = new_root(L"two");
    Told told;
    SessionRecorder r(setup_for(root, told));
    Show show{s, r};
    r.game(7, L"Game A", 0);
    show.until(66'000);
    show.left(66'000);
    show.game(8, L"Game B", 66'000);
    show.until(136'000);
    r.stop();
    r.finish();
    const auto a = made(root, L"Game A"), b = made(root, L"Game B");
    expect(a.size() == 1 && b.size() == 1, "another game: two files");
    const Seen sa = a.empty() ? Seen{} : look(a[0]), sb = b.empty() ? Seen{} : look(b[0]);
    expect(pictures_right(sa, {{66, 999}}, 0) && pictures_right(sb, {{0, 66}}, 0), "each with its own pictures only");
    std::printf("A until %lld ms, B from %lld ms\n", sa.pictures.empty() ? -1 : picture_ms(sa, sa.pictures.size() - 1), picture_ms(sb, 0));
    expect(picture_ms(sb, 0) <= 67'500 && !sa.pictures.empty() && picture_ms(sa, sa.pictures.size() - 1) > 65'000, "and nearly all of them");
  }
  {
    const std::wstring root = new_root(L"closed");
    Told told;
    SessionRecorder r(setup_for(root, told));
    Show show{s, r};
    r.game(7, L"Game A", 0);
    show.until(62'000);
    show.left(62'000);
    show.until(66'000);
    r.closed(7);
    show.until(70'000);
    show.game(7, L"Game A", 70'000);  // another process with the same number
    show.until(136'000);
    r.stop();
    r.finish();
    const auto files = made(root, L"Game A");
    expect(files.size() == 2, "closed on the desktop: the next start is a new session");
    if (files.size() == 2) expect(pictures_right(look(files[0]), desktop, 0) && pictures_right(look(files[1]), desktop, 0), "both whole");
  }
  for (const bool other : {false, true}) {  // a last look at the game, or at another one, too short for a fragment of its own
    const std::wstring root = new_root(other ? L"glance" : L"short");
    Told told;
    SessionRecorder r(setup_for(root, told));
    Show show{s, r};
    r.game(7, L"Game A", 0);
    show.until(62'000);
    show.left(62'000);
    show.until(70'000);
    show.game(other ? 8 : 7, other ? L"Game B" : L"Game A", 70'000);
    show.until(70'450);
    show.left(70'450);
    if (!other) r.closed(7);
    show.until(80'000);
    bool over = false;
    for (int i = 0; i < 300 && !over; ++i) {
      Sleep(10);
      std::lock_guard lock(told.mu);
      over = told.on == std::vector<bool>{true, false};
    }
    expect(over && made(root, L"Game B").empty(), other ? "a glance at another game: the session is over" : "closed after a short visit: the session is over");
    r.stop();
    r.finish();
    expect(made(root, L"Game A").size() == 1, "and there is one");
  }
}

// One finished session of 66 s in `root`.
uint64_t older_session(const Stream& s, const std::wstring& root) {
  Told told;
  SessionRecorder r(setup_for(root, told));
  Show show{s, r};
  r.game(5, L"Old", 0);
  show.until(66'000);
  r.stop();
  r.finish();
  const auto old = made(root, L"Old");
  return old.size() == 1 ? size_of(old[0]) : 0;
}

void check_space_rules(const Stream& s) {
  {
    const std::wstring root = new_root(L"limit");
    const uint64_t old = older_session(s, root);
    Told told;
    SessionRecorder r(setup_for(root, told, [old] { return old + 1'000'000; }));
    Show show{s, r};
    r.game(7, L"Game A", 0);
    show.until(62'000);
    for (int i = 0; i < 300 && !made(root, L"Old").empty(); ++i) Sleep(10);
    expect(old > 0 && made(root, L"Old").empty() && told.stops() == 0, "over the limit: the older one goes");
    r.stop();
    r.finish();
    expect(made(root, L"Game A").size() == 1, "and the new one stays");
  }
  {  // one is finished just as the folders are looked through: it counts once
    const std::wstring root = new_root(L"once");
    const uint64_t old = older_session(s, root);
    Told told;
    std::atomic<bool> ready{false}, go{false}, finished{false}, looked{false};
    const auto wait = [](const std::atomic<bool>& x) {
      for (int i = 0; i < 1000 && !x; ++i) Sleep(10);
    };
    auto setup = setup_for(root, told, [old] { return old * 5 / 2; });
    setup.pause = [&](SessionRecorder::At at) {
      if (at == SessionRecorder::At::Finish && !ready.exchange(true)) wait(go);
      if (at == SessionRecorder::At::Finished && !finished.exchange(true)) wait(looked);
      if (at == SessionRecorder::At::Look && ready) {
        if (go.exchange(true)) looked = true;  // the look after that one
        else wait(finished);
      }
    };
    SessionRecorder r(std::move(setup));
    Show show{s, r};
    r.game(7, L"Game A", 0);
    show.until(66'000);
    show.left(66'000);
    show.game(8, L"Game B", 66'000);
    show.until(68'000);
    wait(looked);
    expect(old > 0 && looked && made(root, L"Old").size() == 1 && made(root, L"Game A").size() == 1, "one that is just finished counts once");
    r.stop();
    r.finish();
  }
  for (const SessionEnd why : {SessionEnd::Limit, SessionEnd::DriveFull, SessionEnd::Failed}) {
    const int n = int(why);
    const std::wstring root = new_root((L"end" + std::to_wstring(n)).c_str());
    const uint64_t old = why == SessionEnd::DriveFull ? older_session(s, root) : 0;
    Told told;
    std::atomic<uint64_t> limit{uint64_t(1) << 50};
    auto setup = setup_for(root, told, [&limit] { return limit.load(); });
    if (why == SessionEnd::DriveFull) setup.drive_floor = UINT64_MAX;
    if (why == SessionEnd::Failed) {  // a file where the game's folder should be
      CreateDirectoryW(root.c_str(), nullptr);
      put_bytes(root + L"\\Game A", "x", 1);
    }
    SessionRecorder r(std::move(setup));
    Show show{s, r};
    r.game(7, L"Game A", 0);
    show.until(65'000);
    limit = 1'000'000;
    expect(wait_for_stop(told, 1) && told.stopped[0] == std::pair{7u, why}, "stopped for the right reason");
    limit = uint64_t(1) << 50;
    for (int i = 0; i < 5; ++i) {  // to the desktop and back
      show.left(65'000 + i * 1000);
      show.until(65'500 + i * 1000);
      show.game(7, L"Game A", 65'500 + i * 1000);
      show.until(66'000 + i * 1000);
    }
    show.left(70'000);
    show.game(8, L"Game B", 70'000);
    show.until(136'000);
    Sleep(200);
    if (why != SessionEnd::DriveFull) expect(told.stops() == 1, "told once");
    r.stop();
    r.finish();
    if (why == SessionEnd::Limit) expect(made(root, L"Game A").size() == 1 && made(root, L"Game B").size() == 1, "what there was is kept, and another game records");
    if (why == SessionEnd::Failed) expect(made(root, L"Game B").size() == 1, "another game records");
    if (why == SessionEnd::DriveFull) expect(old > 0 && made(root, L"Old").size() == 1 && told.stops() == 2, "nothing is deleted for a full drive");
  }
  const std::wstring root = new_root(L"blocked");
  Told told;
  auto setup = setup_for(root, told);
  setup.blocked_pid = 7;
  SessionRecorder r(std::move(setup));
  Show show{s, r};
  r.game(7, L"Game A", 0);
  show.until(62'000);
  show.left(62'000);
  r.closed(7);
  show.until(70'000);
  show.game(7, L"Game A", 70'000);
  show.until(136'000);
  r.stop();
  r.finish();
  const auto files = made(root, L"Game A");
  expect(files.size() == 1 && told.stops() == 0 && picture_ms(look(files[0]), 0) >= 70'000, "a blocked game: only once it was closed");
}

void check_stuck(const Stream& s) {  // what is filmed is never settled: memory stays within bounds, and replay never waits
  const std::wstring root = new_root(L"stuck");
  Told told;
  SessionRecorder r(setup_for(root, told));
  r.game(7, L"Game A", 0);
  double slowest = 0;
  LARGE_INTEGER hz, a, b;
  QueryPerformanceFrequency(&hz);
  for (const Fragment& f : s.fragments) {
    QueryPerformanceCounter(&a);
    r.fragment(s.header, {f.bytes.data(), f.bytes.size(), f.offset, f.starts, f.lengths});
    QueryPerformanceCounter(&b);
    slowest = std::max(slowest, double(b.QuadPart - a.QuadPart) * 1000 / double(hz.QuadPart));
  }
  std::printf("the tap takes %.2f ms at most\n", slowest);
  r.stop();
  r.finish();
  expect(slowest < 50, "the tap never waits");
}

// --- --kill ------------------------------------------------------------------------------------------------------

void save_stream(const Stream& s, const std::wstring& path) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return;
  const auto put = [&](uint64_t v) { fwrite(&v, sizeof v, 1, f); };
  const auto bytes = [&](const std::vector<uint8_t>& b) { put(b.size()), fwrite(b.data(), 1, b.size(), f); };
  bytes(s.header);
  put(s.fragments.size());
  for (const Fragment& x : s.fragments) {
    bytes(x.bytes), put(x.offset), put(uint64_t(x.from)), put(uint64_t(x.to)), put(x.starts.size());
    for (const TrackStart& t : x.starts) put(t.track_id), put(t.start);
  }
  fclose(f);
}
Stream load_stream(const std::wstring& path) {
  Stream s;
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return s;
  const auto get = [&] {
    uint64_t v = 0;
    return fread(&v, sizeof v, 1, f) == 1 ? v : 0;
  };
  const auto bytes = [&](std::vector<uint8_t>& b) {
    b.resize(size_t(get()));
    if (fread(b.data(), 1, b.size(), f) != b.size()) b.clear();
  };
  bytes(s.header);
  s.fragments.resize(size_t(get()));
  for (Fragment& x : s.fragments) {
    bytes(x.bytes), x.offset = get(), x.from = int64_t(get()), x.to = int64_t(get());
    x.starts.resize(size_t(get()));
    for (TrackStart& t : x.starts) t.track_id = uint32_t(get()), t.start = get();
  }
  fclose(f);
  return s;
}
struct Progress {  // of the process that is killed
  volatile LONG64 written_ms;
  volatile LONG going;  // 1: over a minute is written, 2: finishing, 3: finished
};
int child(const std::wstring& stream, const std::wstring& file, const std::wstring& shared) {
  const Stream s = load_stream(stream);
  const HANDLE m = OpenFileMappingW(FILE_MAP_WRITE, FALSE, shared.c_str());
  Progress* told = m ? static_cast<Progress*>(MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(Progress))) : nullptr;
  SessionWriter w;
  if (!told || FAILED(w.open(file, s.header, kNames))) return 1;
  w.mark(5000);
  for (const Fragment& f : s.fragments) {
    w.push({f.bytes, f.starts, f.offset, false});
    while (w.queued() > 0) Sleep(0);
    told->written_ms = f.to;
    if (f.to > 62'000) {
      told->going = 1;
      Sleep(4);
    }
  }
  told->going = 2;
  w.finish();
  told->going = 3;
  Sleep(INFINITE);
  return 0;
}
void kill_runs(const Stream& s) {
  const std::wstring dir = probe_dir(), stream = dir + L"\\stream.bin";
  save_stream(s, stream);
  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::atomic<int> next{0}, good{0}, finishing{0};
  std::atomic<int64_t> most{0};
  std::vector<std::thread> threads;
  for (int lane = 0; lane < 4; ++lane)
    threads.emplace_back([&, lane] {
      const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      std::mt19937 rnd(unsigned(lane) * 77 + 5);
      for (int i; (i = next++) < 20;) {
        const Place p((L"kill" + std::to_wstring(i)).c_str());
        const std::wstring shared = L"Local\\javil-session-probe-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(i);
        const HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Progress), shared.c_str());
        Progress* told = static_cast<Progress*>(MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Progress)));
        std::wstring line = L"\"" + std::wstring(self) + L"\" --child \"" + stream + L"\" \"" + p.file + L"\" " + shared;
        STARTUPINFOW si{sizeof si};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) continue;
        const LONG stage = i % 2 ? 2 : 1;  // half of them while it finishes, which takes a few ms
        while (told->going < stage && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) Sleep(0);
        if (stage == 1) Sleep(rnd() % 400);
        else for (volatile unsigned spin = rnd() % 20'000'000; spin > 0; spin = spin - 1) {}
        TerminateProcess(pi.hProcess, 9);  // started right here
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        const int64_t written = told->written_ms;
        if (told->going == 2) ++finishing;
        HRESULT hr = there(p.part) ? repair_session(p.part, p.root) : S_OK;
        const Seen seen = look(p.file);
        if (SUCCEEDED(hr)) hr = seen.hr;
        const int64_t lost = written - seen.facts.ms;
        for (int64_t was = most; lost > was && !most.compare_exchange_weak(was, lost);) {}
        const bool ok = SUCCEEDED(hr) && pictures_right(seen, {}, 0) && out_of_step(seen) < 3 && lost < 6000 && seen.facts.tracks == kNames &&
                        find_sessions(p.root).size() == 1;
        good += ok;
        if (!ok) std::printf("run %d, stage %ld: hr %08lx, %lld of %lld ms\n", i, told->going, static_cast<unsigned long>(hr), seen.facts.ms, written);
        UnmapViewOfFile(told);
        CloseHandle(m);
        empty_dir(p.root);
      }
      if (SUCCEEDED(co)) CoUninitialize();
    });
  for (std::thread& t : threads) t.join();
  std::printf("20 killed, %d while finishing: %d good, at most %lld ms lost\n", finishing.load(), good.load(), most.load());
  expect(good == 20 && finishing > 0, "every file good after a kill");
}

// --- --full ------------------------------------------------------------------------------------------------------

void full_size(const Stream& s, double gb) {
  ULARGE_INTEGER room{};
  GetDiskFreeSpaceExW(probe_dir().c_str(), &room, nullptr, nullptr);
  if (!expect(double(room.QuadPart) > (gb + 20) * 1e9, "room on the drive")) return;
  const auto all = pick(s, {});
  const auto scales = fmp4::track_timescales(s.header.data(), s.header.size());
  const int64_t round_ms = (all.back().first->to / 1000 + 1) * 1000;
  for (const bool crashed : {false, true}) {
    const Place p(crashed ? L"full-repair" : L"full");
    int rounds = 0;
    ULONGLONG t = GetTickCount64();
    HRESULT hr = S_OK;
    std::wstring path = p.file;
    {
      SessionWriter w;
      w.open(p.file, s.header, kNames);
      while (double(w.bytes()) < gb * 1e9) {  // a round after the other, each a part
        bool first = rounds > 0;
        for (const auto& [f, unused] : all) {
          SessionFragment x{f->bytes, f->starts, f->offset, std::exchange(first, false)};
          for (TrackStart& k : x.starts) k.start += uint64_t(rounds) * uint64_t(round_ms) * scales.at(k.track_id) / 1000;
          while (w.queued() + x.bytes.size() > kSessionQueueBytes) Sleep(1);
          if (!w.push(std::move(x))) return void(expect(false, "written"));
        }
        ++rounds;
      }
      while (w.queued() > 0) Sleep(1);
      std::printf("%.1f GB in %llu s, %d parts\n", double(w.bytes()) / 1e9, (GetTickCount64() - t) / 1000, rounds);
      t = GetTickCount64();
      if (!crashed) hr = w.finish().hr;
    }
    if (crashed) hr = repair_session(p.part, p.root);
    const ULONGLONG took = GetTickCount64() - t;
    t = GetTickCount64();
    ClipFacts facts;
    const HRESULT read = read_facts(path, facts);
    std::printf("%s in %llu ms; %lld ms long; facts in %llu ms\n", crashed ? "repaired" : "finished", took, facts.ms, GetTickCount64() - t);
    expect(SUCCEEDED(hr) && SUCCEEDED(read) && (crashed || took < 10'000), "finished in time");
    const double part = double(facts.ms) / rounds;
    for (const int at : {1, rounds / 2, rounds - 1}) {  // across a cut near the start, the middle and the end
      const Seen seen = look(path, 1, part * at - 4000, part * at + 4000);
      const double off = SUCCEEDED(seen.hr) ? out_of_step(seen) : 1000;
      std::printf("around part %d: %zu pictures, sound at most %.2f ms off\n", at, seen.pictures.size(), off);
      expect(pictures_right(seen, {}, 1) && off < 3, "in step");
    }
    DeleteFileW(path.c_str());
    expect(files_in(p.game) == 0, "deleted");
  }
}

// --- --make and --same -------------------------------------------------------------------------------------------

void make_session(const Stream& s, const std::vector<Stretch>& desktop, const std::wstring& root, double minutes, const std::wstring& name) {
  const std::wstring game = root + L"\\Example Game One";
  CreateDirectoryW(root.c_str(), nullptr);
  CreateDirectoryW(game.c_str(), nullptr);
  const auto all = pick(s, desktop);
  const auto scales = fmp4::track_timescales(s.header.data(), s.header.size());
  const int64_t round_ms = (s.fragments.back().to / 1000 + 1) * 1000;
  SessionWriter w;
  if (!expect(SUCCEEDED(w.open(game + L"\\" + name, s.header, kNames)), "open")) return;
  double ms = 0;
  for (int round = 0; ms < minutes * 60'000; ++round) {
    bool first = round > 0;
    w.mark(round * round_ms + 12'000);
    for (const auto& [f, part] : all) {
      SessionFragment x{f->bytes, f->starts, f->offset, std::exchange(first, false) || part};
      for (TrackStart& k : x.starts) k.start += uint64_t(round) * uint64_t(round_ms) * scales.at(k.track_id) / 1000;
      while (w.queued() + x.bytes.size() > kSessionQueueBytes) Sleep(1);
      if (!w.push(std::move(x))) return void(expect(false, "written"));
      ms += double(f->to - f->from);
    }
  }
  const auto d = w.finish();
  std::printf("%lld ms, %llu bytes\n", d.ms, d.bytes);
  expect(SUCCEEDED(d.hr) && !d.path.empty(), "made");
}

void check_same(const std::wstring& clip, const std::wstring& session, double from, double to) {
  const Seen a = look(clip), b = look(session, 1, from, to);
  if (!expect(SUCCEEDED(a.hr) && SUCCEEDED(b.hr) && !a.pictures.empty() && !b.pictures.empty(), "both read")) return;
  std::vector<int> want;
  for (const auto& [at, n] : b.pictures)
    if (at > from - 1000.0 / kFps + 1 && at < to - 1) want.push_back(n);  // the one shown at `from`, and those after it
  size_t same = 0;
  while (same < want.size() && same < a.pictures.size() && a.pictures[same].second == want[same]) ++same;
  const double off = out_of_step(a);
  std::printf("%zu pictures, %zu wanted, the first %zu the same; from %d to %d; sound at most %.2f ms off; %lld ms, %d x %d, %zu tracks\n",
              a.pictures.size(), want.size(), same, a.pictures.front().second, a.pictures.back().second, off, a.facts.ms, a.facts.w, a.facts.h,
              a.facts.tracks.size());
  expect(same == want.size() && a.pictures.size() == want.size(), "the chosen pictures");
  expect(off < 3, "in step");
  std::vector<int64_t> marks;
  for (const int64_t m : b.facts.moments)
    if (m >= int64_t(from) && m < int64_t(to)) marks.push_back(m - int64_t(from));
  bool right = marks.size() == a.facts.moments.size();
  for (size_t i = 0; right && i < marks.size(); ++i) right = std::llabs(marks[i] - a.facts.moments[i]) <= 1;
  std::printf("%zu marks\n", marks.size());
  expect(right, "marks");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  const std::wstring mode = argc > 1 ? argv[1] : L"";
  if (mode == L"--child" && argc == 5) return child(argv[2], argv[3], argv[4]);
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) || FAILED(MFStartup(MF_VERSION))) return 1;
  if (mode == L"--same" && argc == 6) {
    check_same(argv[2], argv[3], _wtof(argv[4]), _wtof(argv[5]));
    MFShutdown();
    return g_bad ? 1 : 0;
  }
  const std::wstring dir = probe_dir();
  CreateDirectoryW(dir.c_str(), nullptr);
  empty_dir(dir);
  const bool games = mode == L"--recorder";
  const std::vector<Stretch> desktop{games ? Stretch{62, 70} : Stretch{30, 70}};
  Stream s;
  const ULONGLONG t = GetTickCount64();
  const bool plain = mode == L"--kill" || mode == L"--full";
  if (SUCCEEDED(make_stream(dir, plain ? 75 : games ? 136 : 110, plain ? std::vector<Stretch>{} : desktop, s))) {
    std::printf("made %zu fragments in %llu ms\n", s.fragments.size(), GetTickCount64() - t);
    if (mode == L"--make" && argc >= 4) {
      make_session(s, desktop, argv[2], _wtof(argv[3]), argc > 4 ? argv[4] : kName);
    } else if (mode == L"--kill") {
      kill_runs(s);
    } else if (games) {
      check_comings_and_goings(s, desktop);
      check_space_rules(s);
      check_stuck(s);
    } else if (mode == L"--full") {
      full_size(s, argc > 2 ? _wtof(argv[2]) : 35);
    } else {
      const auto wanted = [&](const wchar_t* name) { return mode.empty() || mode == name; };
      if (wanted(L"--whole")) check_whole(s);
      if (wanted(L"--cut")) check_cut(s, desktop);
      if (wanted(L"--steps")) check_steps(s, desktop);
      if (wanted(L"--torn")) check_torn(s, desktop);
      if (wanted(L"--strange")) check_short_and_strange(s);
      if (wanted(L"--use")) check_in_use(s);
      if (wanted(L"--trouble")) check_trouble(s);
    }
  } else {
    ++g_bad;
  }
  empty_dir(dir);
  RemoveDirectoryW(dir.c_str());
  MFShutdown();
  std::printf("%d failed\n", g_bad.load());
  return g_bad ? 1 : 0;
}
