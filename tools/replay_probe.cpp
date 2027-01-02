// javil_replay_probe: feeds 60 s of synthetic 720p30 frames and silence through the product Encoder (fragmented MP4
// sink, GPU encoder only, one keyframe a second) into a RingStream (keep 20 s, pieces of 10 s) and checks what it
// keeps; then a short run with a 1-byte cap. Synthetic frames only, never the screen. The frames are written to the
// Encoder's writer directly (no Compositor), so Encoder::write is not exercised; open, the fragmented sink, the GOP
// and write_audio are. Works in %TEMP%\javil-tests\replay-probe\ and deletes it at the end.
// Prints `pieces=<n> kept>=20.0s ok` (n is 3 or 4), `idr_every=<n> frames`, `bytes_per_min=<n> estimate=<n>` (for
// information), `cap pieces=1 ok` and one line per raw-write check; exit code 0 when every check passes.
// With --save: joins clips out of the ring instead (see save_probe) and prints
// `clip=<ms> frames=<n> first_idr_at=<ms> audio_delta_ms=<n>` and `keyframes_match=<n> ok` per run, and
// `failed_save_clean ok`.
// With --big: a stream past 4.3 GB joined whole (see big_run, about 13 GB of disk for a while, all deleted); prints
// `big: ... ok`.
// With --gaps: pictures left out, as when the PC is too busy (see gaps_run): the saved replay must keep their time, and a
// recording too. Prints `gaps: ... ok` and `recording: ... ok`; `--gaps --off` shows the replay without the correction.
#include <windows.h>

#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <strmif.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/fmp4.h"
#include "core/replay_logic.h"
#include "core/moments.h"
#include "core/track_names.h"
#include "recorder/video_parts.h"
#include "replay/joiner.h"
#include "replay/ring_stream.h"

using Microsoft::WRL::ComPtr;
using javil::replay::RingStream;
using javil::replay::Snapshot;

// encoder.cpp refers to the Compositor for Encoder::write and its frame pool; this probe never calls either.
namespace javil::video {
HRESULT Compositor::make_output_view(ID3D11Texture2D*, ID3D11VideoProcessorOutputView**) { return E_NOTIMPL; }
HRESULT Compositor::blit(ID3D11VideoProcessorOutputView*) { return E_NOTIMPL; }
}  // namespace javil::video

namespace {

constexpr UINT32 kW = 1280, kH = 720, kFps = 30, kRate = 48000;

bool g_ok = true;
void check(bool cond, const char* what) {
  if (!cond) {
    std::printf("FAIL %s\n", what);
    g_ok = false;
  }
}

#define HR(x)                                                                               \
  do {                                                                                      \
    const HRESULT hr_ = (x);                                                                \
    if (FAILED(hr_)) {                                                                      \
      std::printf("FAIL %s line %d: 0x%08lx\n", #x, __LINE__, static_cast<unsigned long>(hr_)); \
      return hr_;                                                                           \
    }                                                                                       \
  } while (0)

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

uint64_t file_size(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA a{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
  return uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow;
}

size_t count_files(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return 0;
  size_t n = 0;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ++n;
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return n;
}

// Whole snapshot on disk: header, each piece exactly its bytes (or more for the live one) starting with a moof,
// pieces back to back in the virtual stream starting right after the header.
void check_snapshot(const Snapshot& s, bool final) {
  const auto& pieces = s.ring.pieces();
  check(s.piece_paths.size() == pieces.size(), "one path per piece");
  check(file_size(s.header_path) == s.header_bytes && s.header_bytes > 0, "header file");
  check(s.video_track_id != 0 && !s.audio_track_ids.empty() && s.audio_track_ids[0] != s.video_track_id, "track ids");
  uint64_t next = s.header_bytes;
  bool first = true;
  for (size_t i = 0; i < pieces.size() && i < s.piece_paths.size(); ++i) {
    const auto& p = pieces[i];
    const uint64_t on_disk = file_size(s.piece_paths[i]);
    check(final || i + 1 == pieces.size() ? on_disk >= p.bytes : on_disk == p.bytes, "piece file size");
    if (final) check(on_disk == p.bytes, "final piece file size");
    if (!first) check(p.start == next, "pieces back to back");
    first = false;
    next = p.start + p.bytes;
    uint64_t sum = 0;
    for (size_t k = 0; k < p.frag_bytes.size(); ++k) {
      check(p.frag_offset[k] == p.start + sum, "fragments back to back");
      sum += p.frag_bytes[k];
    }
    check(sum == p.bytes, "fragment bytes add up");
    HANDLE h = CreateFileW(s.piece_paths[i].c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    uint8_t head[8] = {};
    DWORD got = 0;
    if (h != INVALID_HANDLE_VALUE) {
      ReadFile(h, head, sizeof head, &got, nullptr);
      CloseHandle(h);
    }
    check(got == 8 && head[4] == 'm' && head[5] == 'o' && head[6] == 'o' && head[7] == 'f', "piece starts with moof");
  }
}

// Video time in the kept pieces, with or without the live (last) one.
double kept_seconds(const Snapshot& s, bool with_live) {
  const auto& pieces = s.ring.pieces();
  uint64_t v = 0;
  for (size_t i = 0; i < pieces.size(); ++i)
    if (with_live || i + 1 < pieces.size()) v += pieces[i].video_total();
  return s.ring.video_timescale() ? double(v) / s.ring.video_timescale() : 0;
}

// Synthetic NV12 frames and the device they live on.
struct Source {
  javil::video::Gpu gpu;
  std::vector<ComPtr<ID3D11Texture2D>> pool;
  std::vector<uint8_t> nv12;
};

HRESULT make_source(Source& e) {
  HR(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                       D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                       D3D11_SDK_VERSION, &e.gpu.device, nullptr, &e.gpu.context));
  ComPtr<ID3D10Multithread> mt;
  if (SUCCEEDED(e.gpu.context.As(&mt))) mt->SetMultithreadProtected(TRUE);
  D3D11_TEXTURE2D_DESC td{};
  td.Width = kW;
  td.Height = kH;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET;
  e.pool.resize(8);
  for (auto& t : e.pool) HR(e.gpu.device->CreateTexture2D(&td, nullptr, &t));
  e.nv12.resize(size_t(kW) * kH * 3 / 2);
  return S_OK;
}

// A moving diagonal pattern with a little noise, so the encoder has something to spend bits on.
void fill_frame(Source& e, ID3D11Texture2D* tex, uint32_t frame) {
  uint32_t rng = 0x9e3779b9u ^ frame;
  for (UINT32 y = 0; y < kH; ++y) {
    uint8_t* row = e.nv12.data() + size_t(y) * kW;
    for (UINT32 x = 0; x < kW; ++x) {
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      row[x] = uint8_t(((x + y + frame * 6) & 255) / 2 + 40 + (rng & 15));
    }
  }
  for (size_t i = size_t(kW) * kH; i < e.nv12.size(); ++i) e.nv12[i] = uint8_t(128 + ((i + frame) & 31) - 16);
  e.gpu.context->UpdateSubresource(tex, 0, nullptr, e.nv12.data(), kW, 0);
}

std::vector<uint8_t> read_file(const std::wstring& path) {
  std::vector<uint8_t> data;
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return data;
  LARGE_INTEGER n{};
  if (GetFileSizeEx(h, &n) && n.QuadPart > 0 && n.QuadPart < (1ll << 30)) {
    data.resize(size_t(n.QuadPart));
    DWORD got = 0;
    if (!ReadFile(h, data.data(), DWORD(data.size()), &got, nullptr) || got != data.size()) data.clear();
  }
  CloseHandle(h);
  return data;
}

// Keyframe spacing of the video track over the kept fragments, from the length-prefixed (AVCC) samples in each mdat:
// the sizes come from the moof's runs, the NAL types from the bytes. Returns the number of video samples between
// consecutive IDR samples in `gaps`; false when the bytes do not parse.
bool idr_gaps(const Snapshot& s, std::vector<uint32_t>& gaps) {
  uint64_t since = 0;
  bool seen = false;
  for (const auto& path : s.piece_paths) {
    const auto data = read_file(path);
    size_t pos = 0;
    while (pos + 8 <= data.size()) {
      const auto frag = javil::fmp4::parse_moof(data.data() + pos, data.size() - pos, pos);
      if (!frag || frag->moof_offset + frag->moof_size + frag->mdat_size > data.size()) return pos + 8 > data.size();
      uint64_t at = pos + frag->moof_size + 8;  // the mdat payload (a plain 32-bit-size mdat header)
      for (const auto& t : frag->tracks) {
        for (const uint32_t size : t.sample_sizes) {
          if (at + size > data.size()) return false;
          if (t.track_id == s.video_track_id) {
            bool idr = false;
            for (uint64_t n = at; n < at + size;) {  // 4-byte length, then the NAL
              if (n + 4 > at + size) return false;
              const uint32_t len = uint32_t(data[n]) << 24 | uint32_t(data[n + 1]) << 16 | uint32_t(data[n + 2]) << 8 | data[n + 3];
              if (len == 0 || n + 4 + len > at + size) return false;
              if ((data[n + 4] & 0x1f) == 5) idr = true;
              n += 4 + len;
            }
            if (idr) {
              if (seen) gaps.push_back(uint32_t(since));
              seen = true;
              since = 0;
            }
            ++since;
          }
          at += size;
        }
      }
      if (at != pos + frag->moof_size + 8 + (frag->mdat_size - 8)) return false;  // every sample accounted for
      pos += frag->moof_size + frag->mdat_size;
    }
  }
  return true;
}

// Tone amplitude of track `t` of `n`: 0.1, 0.2, 0.4 for three, 0.05 * (t + 1) for more.
double track_amplitude(int t, int n) { return n <= 3 ? 0.1 * double(1 << t) : 0.05 * double(t + 1); }

// Audio for frame `f` of every track: one track silent (a single track), else a 440 Hz tone whose amplitude doubles with
// the track (0.1, 0.2, 0.4), so each track is told apart by its level. A track past 1 starts `late_samples` late.
HRESULT write_tracks(javil::video::Encoder& enc, uint32_t f, int audio_tracks, int64_t late_samples) {
  constexpr uint32_t per = kRate / kFps;
  std::vector<float> buf(size_t(per) * 2);
  for (int t = 0; t < audio_tracks; ++t) {
    const int64_t first = int64_t(f) * per;
    if (t == 2 && first < late_samples) continue;  // no samples yet: its traf has a tfhd but no trun
    for (uint32_t i = 0; i < per; ++i) {
      const double ph = 6.283185307179586 * 440.0 * double(first + int64_t(i)) / double(kRate);
      const float v = audio_tracks > 1 ? float(track_amplitude(t, audio_tracks) * std::sin(ph)) : 0.0f;
      buf[size_t(i) * 2] = buf[size_t(i) * 2 + 1] = v;
    }
    HR(enc.write_audio(size_t(t), first, buf));
  }
  return S_OK;
}

// Until all that was written has come out of the encoder, and the sink has had a moment to pass it on.
void wait_for_encoder(javil::video::Encoder& enc) {
  for (int waited = 0; waited < 20'000; waited += 5) {
    MF_SINK_WRITER_STATISTICS st{sizeof st};
    if (FAILED(enc.writer()->GetStatistics(0, &st)) || st.qwNumSamplesEncoded >= st.qwNumSamplesReceived) break;
    Sleep(5);
  }
  Sleep(200);
}

// Runs `seconds` of content into `ring` through the product Encoder (fragmented sink, hardware only, GOP = fps). At
// `hold_at` seconds (if > 0) takes a snapshot, keeps writing for 10 s while held, checks no snapshot file went away,
// then ends the save and checks eviction caught up.
HRESULT run(Source& e, RingStream* ring, uint32_t seconds, uint32_t hold_at, int audio_tracks = 1,
            int64_t late_samples = 0) {
  javil::video::Encoder enc;
  javil::video::EncoderTarget target;
  target.fragmented = ring;
  javil::video::EncoderOptions opt;
  opt.allow_software = false;
  opt.gop_seconds = 1;
  bool stepped = false;
  const javil::EncodeChoice want{{int(kW), int(kH)}, int(kFps), 15};
  HR(enc.open(e.gpu, target, want.out, want, audio_tracks, opt, stepped));
  QWORD pos = ~QWORD(0);
  check(SUCCEEDED(ring->GetCurrentPosition(&pos)) && pos == 0, "stream still at 0 after open");
  if (pos == 0) std::printf("pos_after_open=0 ok\n");
  check(!stepped && enc.hardware() && enc.audio_streams().size() == size_t(audio_tracks) && !enc.audio_refused(),
        "encoder: hardware, no step down, every audio track kept");
  const uint32_t frames = seconds * kFps;
  Snapshot held;
  bool holding = false;
  for (uint32_t f = 0; f < frames; ++f) {
    if (hold_at && f == hold_at * kFps) {
      held = ring->begin_save();
      holding = true;
      check_snapshot(held, false);
    }
    if (holding && f == (hold_at + 10) * kFps) {
      wait_for_encoder(enc);
      for (const auto& p : held.piece_paths) check(exists(p), "held piece kept until end_save");
      ring->end_save();
      holding = false;
      check(!held.piece_paths.empty() && !exists(held.piece_paths.front()), "eviction caught up after end_save");
    }
    ID3D11Texture2D* tex = e.pool[f % e.pool.size()].Get();
    fill_frame(e, tex, f);
    ComPtr<IMFMediaBuffer> buf;
    HR(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), tex, 0, FALSE, &buf));
    ComPtr<IMF2DBuffer> b2;
    DWORD len = 0;
    if (SUCCEEDED(buf.As(&b2))) b2->GetContiguousLength(&len);
    buf->SetCurrentLength(len);
    ComPtr<IMFSample> s;
    HR(MFCreateSample(&s));
    s->AddBuffer(buf.Get());
    s->SetSampleTime(LONGLONG(f) * 10'000'000 / kFps);
    s->SetSampleDuration(10'000'000 / kFps);
    HR(enc.writer()->WriteSample(0, s.Get()));  // the fragmented sink's video stream is 0
    HR(write_tracks(enc, f, audio_tracks, late_samples));
  }
  if (holding) ring->end_save();
  // The frames come faster than in real time: let a busy card finish them, or an unknown part of the end is missing.
  wait_for_encoder(enc);
  // No finalize: replay never finalizes (it would seek back). Release the writer and the sink.
  enc.abandon();
  return ring->failed() ? ring->error() : S_OK;
}

std::wstring probe_dir() {
  wchar_t base[MAX_PATH];
  const DWORD n = GetTempPathW(MAX_PATH, base);
  std::wstring dir(base, n);
  dir += L"javil-tests";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\replay-probe";
}

// Leftovers of an earlier run that stopped half way.
void empty_dir(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((dir + L"\\*.bin").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    const std::wstring path = dir + L"\\" + fd.cFileName;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(path.c_str());
    else DeleteFileW(path.c_str());
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

constexpr uint32_t fcc(const char (&t)[5]) {
  return uint32_t(uint8_t(t[0])) << 24 | uint32_t(uint8_t(t[1])) << 16 | uint32_t(uint8_t(t[2])) << 8 | uint8_t(t[3]);
}
void be32(std::vector<uint8_t>& b, uint32_t v) {
  for (int i = 3; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i)));
}
std::vector<uint8_t> box(const char (&type)[5], const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> b;
  be32(b, uint32_t(payload.size() + 8));
  be32(b, fcc(type));
  b.insert(b.end(), payload.begin(), payload.end());
  return b;
}
std::vector<uint8_t> cat(std::vector<uint8_t> a, const std::vector<uint8_t>& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

void be64(std::vector<uint8_t>& b, uint64_t v) {
  be32(b, uint32_t(v >> 32));
  be32(b, uint32_t(v));
}

// ftyp + moov with one video track (id 1, timescale 30000).
std::vector<uint8_t> raw_header() {
  std::vector<uint8_t> tkhd, mdhd, hdlr;
  for (uint32_t v : {0u, 0u, 0u, 1u, 0u, 0u}) be32(tkhd, v);  // version/flags, times, track id 1
  for (uint32_t v : {0u, 0u, 0u, 30000u, 0u, 0u}) be32(mdhd, v);
  for (uint32_t v : {0u, 0u, fcc("vide"), 0u, 0u, 0u}) be32(hdlr, v);
  hdlr.push_back(0);
  const auto trak = box("trak", cat(box("tkhd", tkhd), box("mdia", cat(box("mdhd", mdhd), box("hdlr", hdlr)))));
  return cat(box("ftyp", std::vector<uint8_t>(8, 0)), box("moov", trak));
}

// moof + mdat holding one 1 s video sample of `payload` bytes.
std::vector<uint8_t> raw_fragment(uint32_t payload) {
  std::vector<uint8_t> mfhd, tfhd, trun;
  be32(mfhd, 0);
  be32(mfhd, 1);
  be32(tfhd, 0x000001);
  be32(tfhd, 1);
  be64(tfhd, 0);
  for (uint32_t v : {0x000f01u, 1u, 0u, 30000u, payload, 0x02000000u, 0u}) be32(trun, v);
  const auto traf = box("traf", cat(box("tfhd", tfhd), box("trun", trun)));
  return cat(box("moof", cat(box("mfhd", mfhd), traf)), box("mdat", std::vector<uint8_t>(payload, 0x5a)));
}

// Raw writes without an encoder: seeks away from the end are refused, a box other than mdat after a moof fails the
// stream, and the failure sticks.
HRESULT check_raw(const std::wstring& dir) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, 0, ring));
  const auto header = raw_header();
  ULONG done = 0;
  HR(ring->Write(header.data(), ULONG(header.size()), &done));
  QWORD pos = 0;
  check(SUCCEEDED(ring->Seek(msoCurrent, 0, 0, &pos)) && pos == header.size(), "raw: seek to the end");
  check(SUCCEEDED(ring->SetCurrentPosition(header.size())), "raw: set position to the end");
  check(ring->Seek(msoBegin, 0, 0, &pos) == E_NOTIMPL, "raw: seek back refused");
  check(ring->SetCurrentPosition(4) == E_NOTIMPL, "raw: set position back refused");
  BYTE buf[4];
  check(ring->Read(buf, 4, &done) == E_NOTIMPL, "raw: read refused");
  const auto stray = cat(box("moof", {}), box("free", {}));
  check(ring->Write(stray.data(), ULONG(stray.size()), &done) == E_UNEXPECTED, "raw: free after moof fails");
  check(ring->failed() && ring->error() == E_UNEXPECTED, "raw: failed");
  check(ring->Write(stray.data(), 1, &done) == E_UNEXPECTED && done == 0, "raw: write after failure");
  check(ring->BeginWrite(stray.data(), 1, nullptr, nullptr) == E_POINTER, "raw: begin write needs a callback");
  const Snapshot s = ring->begin_save();
  check(s.video_track_id == 1 && s.ring.video_timescale() == 30000 && s.ring.pieces().empty(), "raw: header parsed");
  ring->end_save();
  ring->delete_all();
  check(count_files(dir) == 0, "raw: directory empty after delete_all");
  std::printf("raw seeks, stray box, sticky failure %s\n", g_ok ? "ok" : "FAIL");
  return S_OK;
}

// A box declaring 4 bytes fails the stream at once, before any more bytes arrive.
HRESULT check_bad_size(const std::wstring& dir) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, 0, ring));
  const auto header = raw_header();
  ULONG done = 0;
  HR(ring->Write(header.data(), ULONG(header.size()), &done));
  const uint8_t bad[8] = {0, 0, 0, 4, 'm', 'o', 'o', 'f'};
  check(ring->Write(bad, sizeof bad, &done) == E_UNEXPECTED && ring->failed(), "size-4 box fails at once");
  ring->delete_all();
  check(count_files(dir) == 0, "bad size: directory empty after delete_all");
  std::printf("bad box size %s\n", g_ok ? "ok" : "FAIL");
  return S_OK;
}

// A piece file that cannot be created (a folder sits at its name): the stream fails, and a snapshot afterwards holds
// only fragments that are on disk, byte for byte.
HRESULT check_write_failure(const std::wstring& dir) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 1.0, 0, ring));
  const std::wstring blocker = dir + L"\\piece-1.bin";
  CreateDirectoryW(blocker.c_str(), nullptr);
  const auto header = raw_header();
  ULONG done = 0;
  HR(ring->Write(header.data(), ULONG(header.size()), &done));
  const auto frag = raw_fragment(5000);
  HR(ring->Write(frag.data(), ULONG(frag.size()), &done));  // piece 0
  const HRESULT hr = ring->Write(frag.data(), ULONG(frag.size()), &done);  // opens piece 1: fails
  check(FAILED(hr) && ring->failed() && ring->error() == hr, "blocked piece fails the stream");
  const Snapshot s = ring->begin_save();
  check(s.error == hr, "snapshot carries the error");
  check(s.ring.pieces().size() == 1 && s.piece_paths.size() == 1, "snapshot keeps only the written piece");
  uint64_t ring_bytes = 0, disk_bytes = 0;
  for (size_t i = 0; i < s.ring.pieces().size() && i < s.piece_paths.size(); ++i) {
    ring_bytes += s.ring.pieces()[i].bytes;
    disk_bytes += file_size(s.piece_paths[i]);
  }
  check(ring_bytes == frag.size() && ring_bytes == disk_bytes, "snapshot bytes equal the bytes on disk");
  ring->delete_all();  // while held: waits for end_save
  check(exists(s.piece_paths.empty() ? blocker : s.piece_paths[0]), "delete_all waits while held");
  ring->end_save();
  RemoveDirectoryW(blocker.c_str());
  check(count_files(dir) == 0, "write failure: directory empty after end_save");
  std::printf("write failure snapshot=%llu bytes disk=%llu bytes %s\n", static_cast<unsigned long long>(ring_bytes),
              static_cast<unsigned long long>(disk_bytes), g_ok ? "ok" : "FAIL");
  return S_OK;
}

// An oversized choice, hardware only, into a fresh stream: opens (stepped or not) or is refused; only reported.
// NV12 frames of any size, uploaded once and cycled: `noise` makes each one incompressible (a high bitrate), otherwise
// a cheap moving pattern.
HRESULT make_pool(Source& e, javil::Size size, size_t n, bool noise, std::vector<ComPtr<ID3D11Texture2D>>& pool) {
  D3D11_TEXTURE2D_DESC td{};
  td.Width = UINT(size.w);
  td.Height = UINT(size.h);
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_NV12;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_RENDER_TARGET;
  std::vector<uint8_t> nv12(size_t(size.w) * size.h * 3 / 2);
  pool.resize(n);
  for (size_t k = 0; k < n; ++k) {
    uint32_t rng = 0x9e3779b9u ^ uint32_t(k * 7919 + 1);
    for (size_t i = 0; i < nv12.size(); ++i) {
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      nv12[i] = noise ? uint8_t(16 + rng % 224) : uint8_t(((i % size_t(size.w)) + k * 9) & 255);
    }
    HR(e.gpu.device->CreateTexture2D(&td, nullptr, &pool[k]));
    e.gpu.context->UpdateSubresource(pool[k].Get(), 0, nullptr, nv12.data(), UINT(size.w), 0);
  }
  return S_OK;
}

// Frame `f` (pool[f % n]) and its share of silence, at `fps`, through the fragmented writer.
HRESULT write_pooled(javil::video::Encoder& enc, const std::vector<ComPtr<ID3D11Texture2D>>& pool, int fps,
                     uint64_t f) {
  ComPtr<IMFMediaBuffer> buf;
  HR(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), pool[size_t(f % pool.size())].Get(), 0, FALSE, &buf));
  ComPtr<IMF2DBuffer> b2;
  DWORD len = 0;
  if (SUCCEEDED(buf.As(&b2))) b2->GetContiguousLength(&len);
  buf->SetCurrentLength(len);
  ComPtr<IMFSample> s;
  HR(MFCreateSample(&s));
  s->AddBuffer(buf.Get());
  s->SetSampleTime(LONGLONG(f * 10'000'000 / uint64_t(fps)));
  s->SetSampleDuration(10'000'000 / fps);
  HR(enc.writer()->WriteSample(0, s.Get()));
  const uint32_t per_frame = kRate / uint32_t(fps);
  static const std::vector<float> silence(size_t(kRate) * 2, 0.0f);
  const std::vector<float> part(silence.begin(), silence.begin() + ptrdiff_t(per_frame) * 2);
  return enc.write_audio(0, int64_t(f) * per_frame, part);
}

HRESULT check_stepdown(const std::wstring& dir, Source& e) {
  const std::wstring sub = dir + L"\\stepdown";
  CreateDirectoryW(sub.c_str(), nullptr);
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(sub, 20.0, 10.0, 0, ring));
  {
    javil::video::Encoder enc;
    javil::video::EncoderTarget target;
    target.fragmented = ring.Get();
    javil::video::EncoderOptions opt;
    opt.allow_software = false;
    opt.gop_seconds = 1;
    const javil::EncodeChoice want{{8192, 4320}, int(kFps), 15};
    bool stepped = false;
    const HRESULT hr = enc.open(e.gpu, target, want.out, want, 1, opt, stepped);
    if (SUCCEEDED(hr))
      std::printf("stepdown stepped=%d choice=%dx%d ok\n", stepped ? 1 : 0, enc.choice().out.w, enc.choice().out.h);
    else
      std::printf("stepdown refused 0x%08lx\n", static_cast<unsigned long>(hr));
    if (SUCCEEDED(hr)) {
      // The refused attempts shut their sinks down over the same stream: the one that opened must still write into it.
      std::vector<ComPtr<ID3D11Texture2D>> pool;
      HR(make_pool(e, enc.choice().out, 4, false, pool));
      const int fps = enc.choice().fps;
      HRESULT w = S_OK;
      for (uint64_t f = 0; f < uint64_t(3 * fps) && SUCCEEDED(w); ++f) w = write_pooled(enc, pool, fps, f);
      // A 4K hardware encoder lags well behind the writes: wait (up to 10 s) for its fragments.
      Snapshot s;
      uint64_t bytes = 0;
      for (int waited = 0; waited < 100; ++waited) {
        s = ring->begin_save();
        ring->end_save();
        bytes = 0;
        for (const auto& p : s.ring.pieces()) bytes += p.bytes;
        if (bytes > 0 || ring->failed()) break;
        Sleep(100);
      }
      const bool ok = SUCCEEDED(w) && !ring->failed() && s.header_bytes > 0 && !s.ring.pieces().empty() && bytes > 0;
      check(ok, "stepped writer writes into the ring");
      std::printf("stepdown write hr=0x%08lx failed=%d header=%llu pieces=%zu bytes=%llu %s\n",
                  static_cast<unsigned long>(w), ring->failed() ? 1 : 0,
                  static_cast<unsigned long long>(s.header_bytes), s.ring.pieces().size(),
                  static_cast<unsigned long long>(bytes), ok ? "ok" : "FAIL");
    }
    enc.abandon();
  }
  ring->delete_all();
  ring.Reset();
  empty_dir(sub);
  RemoveDirectoryW(sub.c_str());
  return S_OK;
}

HRESULT probe() {
  const std::wstring dir = probe_dir();
  CreateDirectoryW(dir.c_str(), nullptr);
  empty_dir(dir);
  Source e;
  HR(make_source(e));

  {  // 60 s, keep 20 s, pieces of 10 s, no byte cap to speak of.
    ComPtr<RingStream> ring;
    HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, ~uint64_t(0), ring));
    HR(run(e, ring.Get(), 60, 25));
    Snapshot s = ring->begin_save();
    check_snapshot(s, true);
    check(count_files(dir) == s.piece_paths.size() + 1, "only header and kept pieces on disk");
    QWORD len = 0;
    ring->GetLength(&len);
    const auto& pieces = s.ring.pieces();
    uint64_t total = 0;
    for (const auto& p : pieces) total += p.bytes;
    check(!pieces.empty() && len >= pieces.back().start + pieces.back().bytes, "length covers the pieces");
    check(s.ring.evicted_video() > 0, "something was evicted");
    const double kept = kept_seconds(s, false), kept_all = kept_seconds(s, true);
    std::vector<uint32_t> gaps;
    const bool parsed = idr_gaps(s, gaps);
    check(parsed && !gaps.empty(), "keyframes: samples parse and there are at least two");
    uint32_t lo = ~0u, hi = 0;
    for (uint32_t g : gaps) lo = std::min(lo, g), hi = std::max(hi, g);
    check(!gaps.empty() && lo == kFps && hi == kFps, "keyframe every fps frames");
    if (lo == hi) std::printf("idr_every=%u frames (%zu gaps)\n", lo, gaps.size());
    else std::printf("idr_every=%u-%u frames (%zu gaps)\n", gaps.empty() ? 0 : lo, hi, gaps.size());
    if (kept_all > 0)
      std::printf("bytes_per_min=%llu estimate=%llu\n", static_cast<unsigned long long>(double(total) / kept_all * 60),
                  static_cast<unsigned long long>(javil::replay_estimate_bytes(15, 1)));
    ring->end_save();
    ring->delete_all();
    ring.Reset();
    check(count_files(dir) == 0, "directory empty after delete_all");
    const bool ok = g_ok && kept >= 20.0 && pieces.size() >= 3 && pieces.size() <= 4;
    std::printf("total=%llu bytes evicted=%.1fs kept=%.1fs (%.1fs before the live piece)\n",
                static_cast<unsigned long long>(total), double(s.ring.evicted_video()) / s.ring.video_timescale(),
                kept_all, kept);
    std::printf("pieces=%zu kept>=20.0s %s\n", pieces.size(), ok ? "ok" : "FAIL");
    if (!ok) g_ok = false;
  }
  {  // 1-byte cap: everything but the live piece goes.
    ComPtr<RingStream> ring;
    HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, 1, ring));
    HR(run(e, ring.Get(), 25, 0));
    Snapshot s = ring->begin_save();
    check_snapshot(s, true);
    const size_t n = s.ring.pieces().size();
    check(count_files(dir) == n + 1, "cap: only header and live piece on disk");
    ring->end_save();
    ring->delete_all();
    ring.Reset();
    check(count_files(dir) == 0, "cap: directory empty after delete_all");
    std::printf("cap pieces=%zu %s\n", n, g_ok && n == 1 ? "ok" : "FAIL");
    if (n != 1) g_ok = false;
  }
  HR(check_stepdown(dir, e));
  HR(check_raw(dir));
  HR(check_bad_size(dir));
  HR(check_write_failure(dir));
  RemoveDirectoryW(dir.c_str());
  check(!exists(dir), "probe directory removed");
  return S_OK;
}

struct ClipInfo {
  int64_t clip_ms = 0, first_frame_ms = -1, audio_delta_ms = 0;
  long long frames = 0, video_samples = 0, keyframes = 0, mismatched = 0;
  bool audio = false;
};

// Native read for the first video and audio times, then a real decode of the video for frames and their span.
HRESULT inspect_clip(const std::wstring& path, ClipInfo& c) {
  {
    ComPtr<IMFSourceReader> r;
    HR(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r));
    std::vector<bool> video;
    for (DWORD i = 0;; ++i) {
      ComPtr<IMFMediaType> t;
      if (FAILED(r->GetNativeMediaType(i, 0, &t))) break;
      GUID major{};
      t->GetMajorType(&major);
      video.push_back(major == MFMediaType_Video);
    }
    LONGLONG first_v = -1, first_a = -1;
    size_t ended = 0;
    while (ended < video.size()) {
      DWORD si = 0, flags = 0;
      LONGLONG ts = 0;
      ComPtr<IMFSample> s;
      HR(r->ReadSample(DWORD(MF_SOURCE_READER_ANY_STREAM), 0, &si, &flags, &ts, &s));
      if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
      if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
        ++ended;
        continue;
      }
      if (!s || si >= video.size()) continue;
      LONGLONG& first = video[si] ? first_v : first_a;
      if (first < 0) first = ts;
      if (!video[si]) continue;
      // The clip's keyframe marks (stss) must be exactly the samples that hold an IDR.
      const bool clean = MFGetAttributeUINT32(s.Get(), MFSampleExtension_CleanPoint, FALSE) != FALSE;
      ComPtr<IMFMediaBuffer> buf;
      HR(s->ConvertToContiguousBuffer(&buf));
      BYTE* p = nullptr;
      DWORD n = 0;
      HR(buf->Lock(&p, nullptr, &n));
      const bool idr = javil::fmp4::sample_has_idr(p, n);
      buf->Unlock();
      ++c.video_samples;
      if (idr) ++c.keyframes;
      if (clean != idr) ++c.mismatched;
    }
    c.audio = first_a >= 0;
    if (c.audio && first_v >= 0) c.audio_delta_ms = (first_a - first_v) / 10'000;
  }
  ComPtr<IMFAttributes> ra;
  HR(MFCreateAttributes(&ra, 1));
  ra->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
  ComPtr<IMFSourceReader> r;
  HR(MFCreateSourceReaderFromURL(path.c_str(), ra.Get(), &r));
  r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
  r->SetStreamSelection(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE);
  ComPtr<IMFMediaType> want;
  HR(MFCreateMediaType(&want));
  want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
  HR(r->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, want.Get()));
  LONGLONG first = -1, end = 0;
  for (;;) {
    DWORD si = 0, flags = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> s;
    HR(r->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &si, &flags, &ts, &s));
    if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) break;
    if (!s) continue;
    LONGLONG dur = 0;
    s->GetSampleDuration(&dur);
    if (first < 0) first = ts;
    end = std::max(end, ts + dur);
    ++c.frames;
  }
  c.first_frame_ms = first < 0 ? -1 : first / 10'000;
  c.clip_ms = first < 0 ? 0 : (end - first) / 10'000;
  return S_OK;
}

// `seconds` of content into a ring keeping 20 s in pieces of `piece_seconds`, then one save of the last
// `want_seconds` (0: everything kept): a cut of want + 5 s, the clip at least want long. The clip must be at least the
// target less one frame and lo_ms..hi_ms long, start with a decoded frame at 0 and have its audio within 50 ms of the
// video.
HRESULT save_run(Source& e, const std::wstring& dir, uint32_t seconds, double piece_seconds, uint32_t want_seconds,
                 int64_t lo_ms, int64_t hi_ms, bool need_evicted, const char* label) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, piece_seconds, ~uint64_t(0), ring));
  HR(run(e, ring.Get(), seconds, 0));
  const Snapshot s = ring->begin_save();
  const uint32_t vts = s.ring.video_timescale();
  const uint64_t want = want_seconds ? uint64_t(want_seconds + 5) * vts : ~uint64_t(0);
  const uint64_t target = want_seconds ? uint64_t(want_seconds) * vts : ~uint64_t(0);
  const std::wstring out = dir + L"\\clip.mp4";
  // One marked in every second of the stream, half a second in, and one a little after its end.
  std::vector<int64_t> moments;
  for (uint32_t i = 0; i < seconds; ++i) moments.push_back(int64_t(i) * 1000 + 500);
  moments.push_back(int64_t(seconds) * 1000 + 300);
  const auto res = javil::replay::join(s, want, target, dir, out, {L"Mix"}, moments);
  check(SUCCEEDED(res.hr), "join succeeded");
  check(count_files(dir) == s.piece_paths.size() + 2, "after join: header, pieces and the clip only");
  check(!exists(dir + L"\\cut.mp4") && !exists(out + L".part"), "cut and part deleted");
  ring->end_save();
  std::printf("%s: saved after %us, evicted=%.1fs kept=%.1fs want=%s hr=0x%08lx duration_ms=%lld bytes=%llu\n", label,
              seconds, double(s.ring.evicted_video()) / vts, kept_seconds(s, true),
              want_seconds ? (std::to_string(want_seconds) + "s+5s").c_str() : "all",
              static_cast<unsigned long>(res.hr), static_cast<long long>(res.duration_ms),
              static_cast<unsigned long long>(res.bytes));
  if (need_evicted) check(s.ring.evicted_video() > 0, "cut starts after evicted history");
  ClipInfo c;
  if (SUCCEEDED(res.hr)) {
    check(res.bytes == file_size(out), "result bytes are the file size");
    HR(inspect_clip(out, c));
  }
  // The clip ends where the kept stream does, so a moment is as far from the clip's end as from the stream's.
  const int64_t stream_ms = int64_t((double(s.ring.evicted_video()) / vts + kept_seconds(s, true)) * 1000 + 0.5);
  const std::vector<int64_t> found = javil::read_moments(out);
  size_t near_by = 0;
  for (int64_t m : found)
    for (int64_t t : moments)
      if (std::llabs((c.clip_ms - m) - (stream_ms - t)) <= 2) ++near_by;
  const bool at_end = !found.empty() && found.back() == res.duration_ms - 1;
  const bool moments_ok = near_by >= size_t(c.clip_ms / 1000) && found.size() <= near_by + 1 && (at_end || stream_ms > moments.back());
  std::printf("moments=%zu right=%zu first=%lld last=%lld stream=%lld %s\n", found.size(), near_by,
              static_cast<long long>(found.empty() ? -1 : found.front()), static_cast<long long>(found.empty() ? -1 : found.back()),
              static_cast<long long>(stream_ms), moments_ok ? "ok" : "FAIL");
  if (!moments_ok) g_ok = false;
  // Never short: at least the target less one frame (the clip's length is counted in whole frames).
  const int64_t target_ms = int64_t(want_seconds) * 1000 - int64_t((1000 + kFps - 1) / kFps);
  const bool long_enough = c.clip_ms >= target_ms && res.duration_ms >= target_ms;
  std::printf("clip_ms=%lld >= target-1frame=%lld %s\n", static_cast<long long>(c.clip_ms),
              static_cast<long long>(target_ms), long_enough ? "ok" : "FAIL");
  const bool ok = SUCCEEDED(res.hr) && long_enough && c.clip_ms >= lo_ms && c.clip_ms <= hi_ms &&
                  c.first_frame_ms == 0 && c.audio &&
                  c.audio_delta_ms <= 50 && c.audio_delta_ms >= -50;
  const bool keys_ok = SUCCEEDED(res.hr) && c.video_samples > 0 && c.mismatched == 0 && c.keyframes > 0;
  std::printf("keyframes_match=%lld (%lld keyframes, %lld mismatched) %s\n", c.video_samples - c.mismatched,
              c.keyframes, c.mismatched, keys_ok ? "ok" : "FAIL");
  if (!keys_ok) g_ok = false;
  std::printf("clip=%lld frames=%lld first_idr_at=%lld audio_delta_ms=%lld (want clip %lld-%lld) %s\n",
              static_cast<long long>(c.clip_ms), c.frames, static_cast<long long>(c.first_frame_ms),
              static_cast<long long>(c.audio_delta_ms), static_cast<long long>(lo_ms), static_cast<long long>(hi_ms),
              ok ? "ok" : "FAIL");
  if (!ok) g_ok = false;
  DeleteFileW(out.c_str());
  ring->delete_all();
  ring.Reset();
  check(count_files(dir) == 0, "save: directory empty afterwards");
  return S_OK;
}

// Time spans per stream of a clip, read natively: each stream's first sample time and end (time + duration).
struct StreamSpan {
  bool video = false;
  LONGLONG first = -1, end = 0;
};
HRESULT stream_spans(const std::wstring& path, std::vector<StreamSpan>& spans) {
  ComPtr<IMFSourceReader> r;
  HR(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r));
  for (DWORD i = 0;; ++i) {
    ComPtr<IMFMediaType> t;
    if (FAILED(r->GetNativeMediaType(i, 0, &t))) break;
    GUID major{};
    t->GetMajorType(&major);
    StreamSpan sp;
    sp.video = major == MFMediaType_Video;
    spans.push_back(sp);
  }
  r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), TRUE);
  std::vector<long long> counts(spans.size(), 0);
  size_t ended = 0;
  while (ended < spans.size()) {
    DWORD si = 0, flags = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> s;
    HR(r->ReadSample(DWORD(MF_SOURCE_READER_ANY_STREAM), 0, &si, &flags, &ts, &s));
    if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
      ++ended;
      continue;
    }
    if (!s || si >= spans.size()) continue;
    LONGLONG dur = 0;
    s->GetSampleDuration(&dur);
    ++counts[si];
    StreamSpan& sp = spans[si];
    if (sp.first < 0) sp.first = ts;
    sp.end = std::max(sp.end, ts + dur);
  }
  for (size_t i = 0; i < counts.size(); ++i) std::printf("stream %zu samples=%lld\n", i, counts[i]);
  return S_OK;
}

// What one sound trak holds, decoded alone.
struct TrakInfo {
  double rms = 0;
  LONGLONG first = -1, end = 0;
};

// Every sound trak of the file in MOOV order (the Source Reader lists them in reverse, which would hide a wrong
// order): the file is copied with every other soun handler renamed, so the reader finds just that trak, which is
// decoded to float and measured.
HRESULT decode_traks(const std::wstring& path, const std::wstring& tmp, std::vector<TrakInfo>& out) {
  const std::vector<uint8_t> bytes = read_file(path);
  size_t lo = 0, hi = 0;
  for (const auto& b : javil::fmp4::top_level_boxes(bytes.data(), bytes.size()))
    if (b.type == fcc("moov")) lo = size_t(b.offset), hi = size_t(b.offset + b.size);
  std::vector<size_t> soun;  // offset of each soun handler type, in file order
  for (size_t i = lo; i + 16 <= hi; ++i)
    if (std::memcmp(&bytes[i], "hdlr", 4) == 0 && std::memcmp(&bytes[i + 12], "soun", 4) == 0) soun.push_back(i + 12);
  for (size_t k = 0; k < soun.size(); ++k) {
    std::vector<uint8_t> copy = bytes;
    for (size_t j = 0; j < soun.size(); ++j)
      if (j != k) std::memcpy(&copy[soun[j]], "zzzz", 4);
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    DWORD wrote = 0;
    WriteFile(h, copy.data(), DWORD(copy.size()), &wrote, nullptr);
    CloseHandle(h);
    TrakInfo ti;
    {
      ComPtr<IMFSourceReader> r;
      HR(MFCreateSourceReaderFromURL(tmp.c_str(), nullptr, &r));
      r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
      r->SetStreamSelection(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
      ComPtr<IMFMediaType> want;
      HR(MFCreateMediaType(&want));
      want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
      want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
      HR(r->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, want.Get()));
      double sum = 0;
      uint64_t n = 0;
      for (;;) {
        DWORD si = 0, flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> s;
        HR(r->ReadSample(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &si, &flags, &ts, &s));
        if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) break;
        if (!s) continue;
        LONGLONG dur = 0;
        s->GetSampleDuration(&dur);
        if (ti.first < 0) ti.first = ts;
        ti.end = std::max(ti.end, ts + dur);
        ComPtr<IMFMediaBuffer> buf;
        HR(s->ConvertToContiguousBuffer(&buf));
        BYTE* p = nullptr;
        DWORD len = 0;
        HR(buf->Lock(&p, nullptr, &len));
        const float* f = reinterpret_cast<const float*>(p);
        for (size_t i = 0; i < len / sizeof(float); ++i) sum += double(f[i]) * double(f[i]);
        n += len / sizeof(float);
        buf->Unlock();
      }
      ti.rms = n ? std::sqrt(sum / double(n)) : 0;
    }
    DeleteFileW(tmp.c_str());
    out.push_back(ti);
  }
  return S_OK;
}

// The three tones (amplitude 0.1, 0.2, 0.4) must come back in that order in the moov, the mix first, and each trak must
// end with the video (within two AAC frames of 1024 samples), i.e. each track got its own skip. The sink does not keep a
// gap at a track's head, so the late third track holds 2 s less sound and ends `third_short` before the video.
void check_track_order(const std::wstring& clip, const std::wstring& tmp, const char* label, LONGLONG video_end,
                       LONGLONG third_short = 0, int n = 3) {
  std::vector<TrakInfo> t;
  const HRESULT hr = decode_traks(clip, tmp, t);
  bool ok = SUCCEEDED(hr) && t.size() == size_t(n);
  const LONGLONG slack = 2 * 1024LL * 10'000'000 / kRate;
  for (size_t i = 0; ok && i < size_t(n); ++i)
    if (const double want = track_amplitude(int(i), n) / std::sqrt(2.0);
        std::fabs(t[i].rms - want) > 0.25 * want || t[i].first > slack ||
        (video_end > 0 && std::llabs(t[i].end - (video_end - (i == 2 ? third_short : 0))) > slack))
      ok = false;
  for (size_t i = 0; i < t.size(); ++i)
    std::printf("%s: moov trak %zu rms=%.4f first_ms=%lld end_ms=%lld video_end_ms=%lld\n", label, i, t[i].rms,
                static_cast<long long>(t[i].first / 10'000), static_cast<long long>(t[i].end / 10'000),
                static_cast<long long>(video_end / 10'000));
  std::printf("%s: sound traks in moov order mix first, each ends with the video %s\n", label, ok ? "ok" : "FAIL");
  if (!ok) g_ok = false;
}

// Three audio tracks (the mix and two sources, the last one 2 s late so its first fragments have no trun and its
// skip differs) through a 3-track encoder into the ring, saved after history was evicted: the clip must hold one video
// and three audio traks in moov order, each audio within two AAC frames of its expected length, with the right tone each.
HRESULT check_three_tracks(Source& e, const std::wstring& dir) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, ~uint64_t(0), ring));
  HR(run(e, ring.Get(), 45, 0, 3, 2 * int64_t(kRate)));
  const Snapshot s = ring->begin_save();
  check(s.audio_track_ids.size() == 3, "ring stream sees three sound tracks");
  check(s.ring.evicted_audio().size() == 3 && s.ring.evicted_audio()[2] != s.ring.evicted_audio()[0],
        "the late track has its own evicted total");
  const std::wstring out = dir + L"\\clip3.mp4";
  const auto res = javil::replay::join(s, ~uint64_t(0), ~uint64_t(0), dir, out, {L"Mix", L"Mic"}, {});  // one name short
  ring->end_save();
  check(SUCCEEDED(res.hr) && javil::read_track_names(out).empty(), "names that do not fit the tracks are left out");
  std::vector<StreamSpan> spans;
  HRESULT hr = SUCCEEDED(res.hr) ? stream_spans(out, spans) : res.hr;
  size_t videos = 0, audios = 0;
  bool ok = SUCCEEDED(hr);
  LONGLONG vdur = 0, vend = 0;
  for (const auto& sp : spans)
    if (sp.video) ++videos, vdur = sp.end - sp.first, vend = sp.end;
  const LONGLONG frame = 1024LL * 10'000'000 / kRate + 1;
  std::vector<LONGLONG> durs;
  for (const auto& sp : spans)
    if (!sp.video) durs.push_back(sp.end - sp.first);
  std::sort(durs.begin(), durs.end());
  audios = durs.size();
  const LONGLONG kLate = 2 * 10'000'000;
  for (size_t i = 0; i < durs.size(); ++i) {
    const LONGLONG want = i == 0 ? vdur - kLate : vdur;  // the late track holds 2 s less sound
    if (std::llabs(durs[i] - want) > 2 * frame) ok = false;
  }
  ok = ok && videos == 1 && audios == 3;
  std::printf("three audio tracks: hr=0x%08lx video=%zu audio=%zu each within two AAC frames of its expected length %s\n",
              static_cast<unsigned long>(hr), videos, audios, ok ? "ok" : "FAIL");
  if (!ok) g_ok = false;
  if (SUCCEEDED(res.hr)) check_track_order(out, dir + L"\\trak.mp4", "saved clip", vend, 2 * 10'000'000);
  DeleteFileW(out.c_str());
  ring->delete_all();
  ring.Reset();
  check(count_files(dir) == 0, "three tracks: directory empty afterwards");
  return S_OK;
}

// Ten audio tracks (the most the separate-tracks setting makes: the mix, Mic, System and seven programs) through the
// fragmented writer into the ring and the plain writer: ten sound traks in moov order, mix first, each with its own
// tone and ending with the video.
HRESULT check_ten_tracks(Source& e, const std::wstring& dir) {
  std::vector<std::wstring> names{L"Mix"};
  for (int i = 2; i <= 10; ++i) names.push_back(L"Track " + std::to_wstring(i));
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, ~uint64_t(0), ring));
  HR(run(e, ring.Get(), 8, 0, 10));
  const Snapshot s = ring->begin_save();
  check(s.audio_track_ids.size() == 10, "ring stream sees ten sound tracks");
  const std::wstring out = dir + L"\\clip10.mp4";
  const auto res = javil::replay::join(s, ~uint64_t(0), ~uint64_t(0), dir, out, names, {});
  ring->end_save();
  std::vector<StreamSpan> spans;
  HRESULT hr = SUCCEEDED(res.hr) ? stream_spans(out, spans) : res.hr;
  LONGLONG vend = 0;
  for (const auto& sp : spans)
    if (sp.video) vend = sp.end;
  std::printf("ten audio tracks (fragmented): join hr=0x%08lx\n", static_cast<unsigned long>(hr));
  check(SUCCEEDED(hr), "ten tracks: clip joined");
  check(javil::read_track_names(out) == names, "ten tracks: the clip names each track");
  if (SUCCEEDED(hr)) check_track_order(out, dir + L"\\trak.mp4", "ten-track clip", vend, 0, 10);
  DeleteFileW(out.c_str());
  ring->delete_all();
  ring.Reset();
  check(count_files(dir) == 0, "ten tracks: directory empty afterwards");

  const std::wstring path = dir + L"\\plain10.mp4";
  {
    javil::video::Encoder enc;
    javil::video::EncoderTarget target;
    target.path = path;
    javil::video::EncoderOptions opt;
    opt.allow_software = false;
    bool stepped = false;
    const javil::EncodeChoice want{{int(kW), int(kH)}, int(kFps), 15};
    HR(enc.open(e.gpu, target, want.out, want, 10, opt, stepped));
    check(enc.audio_streams().size() == 10 && !enc.audio_refused(), "plain encoder keeps ten audio tracks");
    std::vector<ComPtr<ID3D11Texture2D>> pool;
    HR(make_pool(e, enc.choice().out, 4, false, pool));
    for (uint32_t f = 0; f < 5 * kFps; ++f) {
      ComPtr<IMFMediaBuffer> buf;
      HR(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), pool[f % pool.size()].Get(), 0, FALSE, &buf));
      ComPtr<IMF2DBuffer> b2;
      DWORD len = 0;
      if (SUCCEEDED(buf.As(&b2))) b2->GetContiguousLength(&len);
      buf->SetCurrentLength(len);
      ComPtr<IMFSample> smp;
      HR(MFCreateSample(&smp));
      smp->AddBuffer(buf.Get());
      smp->SetSampleTime(LONGLONG(f) * 10'000'000 / kFps);
      smp->SetSampleDuration(10'000'000 / kFps);
      HR(enc.writer()->WriteSample(0, smp.Get()));
      HR(write_tracks(enc, f, 10, 0));
    }
    HR(enc.finalize());
  }
  check(javil::append_track_names(path, names) && javil::read_track_names(path) == names,
        "ten tracks: a recording takes the names");
  check_track_order(path, dir + L"\\trak.mp4", "plain 10-track recording", 0, 0, 10);
  DeleteFileW(path.c_str());
  return S_OK;
}

// The plain recorder's writer (mix added first, then the stems): the moov must hold the tones in the same order.
HRESULT check_plain_order(Source& e, const std::wstring& dir) {
  const std::wstring path = dir + L"\\plain3.mp4";
  {
    javil::video::Encoder enc;
    javil::video::EncoderTarget target;
    target.path = path;
    javil::video::EncoderOptions opt;
    opt.allow_software = false;
    bool stepped = false;
    const javil::EncodeChoice want{{int(kW), int(kH)}, int(kFps), 15};
    HR(enc.open(e.gpu, target, want.out, want, 3, opt, stepped));
    check(enc.audio_streams().size() == 3 && !enc.audio_refused(), "plain encoder keeps three audio tracks");
    std::vector<ComPtr<ID3D11Texture2D>> pool;
    HR(make_pool(e, enc.choice().out, 4, false, pool));
    for (uint32_t f = 0; f < 5 * kFps; ++f) {
      ComPtr<IMFMediaBuffer> buf;
      HR(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), pool[f % pool.size()].Get(), 0, FALSE, &buf));
      ComPtr<IMF2DBuffer> b2;
      DWORD len = 0;
      if (SUCCEEDED(buf.As(&b2))) b2->GetContiguousLength(&len);
      buf->SetCurrentLength(len);
      ComPtr<IMFSample> smp;
      HR(MFCreateSample(&smp));
      smp->AddBuffer(buf.Get());
      smp->SetSampleTime(LONGLONG(f) * 10'000'000 / kFps);
      smp->SetSampleDuration(10'000'000 / kFps);
      HR(enc.writer()->WriteSample(0, smp.Get()));
      HR(write_tracks(enc, f, 3, 0));
    }
    HR(enc.finalize());
  }
  check_track_order(path, dir + L"\\trak.mp4", "plain recording", 0);
  DeleteFileW(path.c_str());
  return S_OK;
}

// A save whose piece file has gone fails and leaves neither the cut nor the .part behind.
HRESULT failed_save(Source& e, const std::wstring& dir) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, ~uint64_t(0), ring));
  HR(run(e, ring.Get(), 25, 0));
  const Snapshot s = ring->begin_save();
  check(!s.piece_paths.empty() && DeleteFileW(s.piece_paths.front().c_str()), "piece file deleted");
  const std::wstring out = dir + L"\\clip.mp4";
  const auto res = javil::replay::join(s, ~uint64_t(0), ~uint64_t(0), dir, out, {}, {});
  const bool ok = FAILED(res.hr) && !exists(out + L".part") && !exists(dir + L"\\cut.mp4") && !exists(out);
  check(ok, "failed save leaves nothing behind");
  ring->end_save();
  ring->delete_all();
  ring.Reset();
  check(count_files(dir) == 0, "failed save: directory empty afterwards");
  std::printf("failed_save_clean hr=0x%08lx %s\n", static_cast<unsigned long>(res.hr), ok ? "ok" : "FAIL");
  return S_OK;
}

// --save: (1) 60 s, keep 20 s, pieces 10 s, save the last 20 s (a cut of 25 s); (2) keep 20 s, save everything
// kept after 25 s (nothing is evicted yet with 10 s pieces, so the clip is the whole ~25 s); (3) the same after 33 s,
// when the first piece has been evicted and the cut starts after evicted history. Also: an empty snapshot is refused.
HRESULT save_probe() {
  const std::wstring dir = probe_dir();
  CreateDirectoryW(dir.c_str(), nullptr);
  empty_dir(dir);
  Source e;
  HR(make_source(e));
  {
    const auto res = javil::replay::join(Snapshot{}, 1, 1, dir, dir + L"\\none.mp4", {}, {});
    check(res.hr == HRESULT_FROM_WIN32(ERROR_NO_DATA) && res.bytes == 0 && count_files(dir) == 0,
          "empty snapshot refused, nothing written");
    std::printf("empty snapshot refused %s\n", g_ok ? "ok" : "FAIL");
  }
  HR(save_run(e, dir, 60, 10.0, 20, 19966, 21100, true, "last 20s of 60s"));
  HR(save_run(e, dir, 25, 10.0, 0, 23500, 25500, false, "all kept after 25s"));
  HR(save_run(e, dir, 33, 10.0, 0, 21000, 24000, true, "all kept after 33s"));
  HR(failed_save(e, dir));
  HR(check_three_tracks(e, dir));
  HR(check_plain_order(e, dir));
  HR(check_ten_tracks(e, dir));
  RemoveDirectoryW(dir.c_str());
  check(!exists(dir), "probe directory removed");
  return S_OK;
}

// --big, in its own folder: incompressible 1080p frames (a pool of noise frames, cycled) at 60 fps into a ring capped
// at 4.75 GB, until the stream is at 6.3 GB: the oldest ~1.6 GB is evicted, so the cut keeps more than 4.3 GB and every
// fragment's tfhd base_data_offset moves down by ~1.6 GB, from above 2^32 to above and below it. The whole ring is
// joined into one clip, which is read through to its last frame (a wrong shift breaks the decode).
HRESULT big_run(Source& e, const std::wstring& dir) {
  constexpr uint64_t kPast = 4'300'000'000ull, kRun = 6'300'000'000ull, kCap = 4'750'000'000ull;
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 1e7, 10.0, kCap, ring));
  javil::video::Encoder enc;
  javil::video::EncoderTarget target;
  target.fragmented = ring.Get();
  javil::video::EncoderOptions opt;
  opt.allow_software = false;
  opt.gop_seconds = 1;
  const javil::EncodeChoice want{{1920, 1080}, 60, 40};
  bool stepped = false;
  HR(enc.open(e.gpu, target, want.out, want, 1, opt, stepped));
  const int fps = enc.choice().fps;
  std::vector<ComPtr<ID3D11Texture2D>> pool;
  HR(make_pool(e, enc.choice().out, 24, true, pool));
  const ULONGLONG t0 = GetTickCount64();
  QWORD pos = 0;
  uint64_t f = 0;
  for (; pos <= kRun; ++f) {
    HR(write_pooled(enc, pool, fps, f));
    if (ring->failed()) return ring->error();
    // The writer does not throttle (recordings are paced in real time): keep the encoder's queue short.
    for (;;) {
      MF_SINK_WRITER_STATISTICS st{sizeof st};
      if (FAILED(enc.writer()->GetStatistics(0, &st)) || st.qwNumSamplesReceived < st.qwNumSamplesProcessed + 8) break;
      Sleep(1);
    }
    if (f % uint64_t(fps) == 0) {
      ring->GetCurrentPosition(&pos);
      if (f % (uint64_t(fps) * 60) == 0)
        std::printf("big: %llu frames, stream %.2f GB, %llu s\n", static_cast<unsigned long long>(f),
                    double(pos) / 1e9, static_cast<unsigned long long>((GetTickCount64() - t0) / 1000));
    }
  }
  const Snapshot s = ring->begin_save();
  uint64_t units = 0, kept_bytes = 0;
  for (const auto& p : s.ring.pieces()) units += p.video_total(), kept_bytes += p.bytes;
  const uint64_t vts = s.ring.video_timescale();
  const int64_t span_ms = vts ? int64_t(units * 1000 / vts) : 0;
  const long long frames_kept = vts ? static_cast<long long>(units * uint64_t(fps) / vts) : 0;
  const uint64_t first_start = s.ring.pieces().empty() ? 0 : s.ring.pieces().front().start;
  std::printf("big: wrote %llu frames, stream %.3f GB, kept %.3f GB in %zu pieces from offset %.3f GB "
              "(shift -%.3f GB), span %lld ms (%lld frames)\n",
              static_cast<unsigned long long>(f), double(pos) / 1e9, double(kept_bytes) / 1e9, s.ring.pieces().size(),
              double(first_start) / 1e9, double(first_start - s.header_bytes) / 1e9, static_cast<long long>(span_ms),
              frames_kept);
  const std::wstring out = dir + L"\\big.mp4";
  const ULONGLONG j0 = GetTickCount64();
  const auto res = javil::replay::join(s, ~uint64_t(0), ~uint64_t(0), dir, out, {}, {});
  ring->end_save();
  enc.abandon();
  std::printf("big: join hr=0x%08lx bytes=%llu duration_ms=%lld in %llu s\n", static_cast<unsigned long>(res.hr),
              static_cast<unsigned long long>(res.bytes), static_cast<long long>(res.duration_ms),
              static_cast<unsigned long long>((GetTickCount64() - j0) / 1000));
  ClipInfo c;
  if (SUCCEEDED(res.hr)) HR(inspect_clip(out, c));
  // The clip starts at the first keyframe of the kept pieces: up to one GOP (1 s) after their start.
  const int64_t frame_ms = (1000 + fps - 1) / fps;
  const bool ok = SUCCEEDED(res.hr) && res.bytes > kPast && kept_bytes > kPast && first_start > (1ull << 30) &&
                  pos > (1ull << 32) + first_start && c.first_frame_ms == 0 && c.audio && c.audio_delta_ms <= 50 &&
                  c.audio_delta_ms >= -50 && c.clip_ms >= span_ms - 1000 - frame_ms &&
                  c.clip_ms <= span_ms + frame_ms && c.frames >= frames_kept - fps && c.frames <= frames_kept &&
                  c.video_samples == c.frames && c.mismatched == 0;
  std::printf("big: clip=%lld frames=%lld (kept %lld) first_idr_at=%lld audio_delta_ms=%lld keyframes=%lld "
              "mismatched=%lld %s\n",
              static_cast<long long>(c.clip_ms), c.frames, frames_kept, static_cast<long long>(c.first_frame_ms),
              static_cast<long long>(c.audio_delta_ms), c.keyframes, c.mismatched, ok ? "ok" : "FAIL");
  if (!ok) g_ok = false;
  ring->delete_all();
  return S_OK;
}

// 20 s at 30 fps in which these pictures are never written.
constexpr std::pair<int, int> kLeftOut[] = {{45, 1}, {75, 2}, {105, 3}, {150, 7}, {200, 1},
                                            {250, 1}, {300, 1}, {333, 3}, {410, 10}, {500, 30}};
constexpr int kGapFrames = 20 * int(kFps), kFlash = 560;  // one white picture, with a tone that starts with it

// Writes them, with all of the sound. `written`: the numbers of the pictures that were.
HRESULT write_with_gaps(Source& e, javil::video::Encoder& enc, javil::PictureTimes* times, std::vector<int>& written) {
  constexpr uint32_t per = kRate / kFps;
  std::vector<float> sound(size_t(per) * 2);
  for (int f = 0; f < kGapFrames; ++f) {
    bool out = false;
    for (const auto& [from, count] : kLeftOut) out = out || (f >= from && f < from + count);
    if (!out) {
      ID3D11Texture2D* tex = e.pool[written.size() % e.pool.size()].Get();
      std::fill(e.nv12.begin(), e.nv12.begin() + ptrdiff_t(kW) * kH, uint8_t(f == kFlash ? 235 : 30 + f % 20));
      std::fill(e.nv12.begin() + ptrdiff_t(kW) * kH, e.nv12.end(), uint8_t(128));
      e.gpu.context->UpdateSubresource(tex, 0, nullptr, e.nv12.data(), kW, 0);
      ComPtr<IMFMediaBuffer> buf;
      HR(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), tex, 0, FALSE, &buf));
      ComPtr<IMF2DBuffer> b2;
      DWORD len = 0;
      if (SUCCEEDED(buf.As(&b2))) b2->GetContiguousLength(&len);
      buf->SetCurrentLength(len);
      ComPtr<IMFSample> s;
      HR(MFCreateSample(&s));
      s->AddBuffer(buf.Get());
      s->SetSampleTime(LONGLONG(f) * 10'000'000 / kFps);
      s->SetSampleDuration(10'000'000 / kFps);
      if (times) times->wrote(f);
      HR(enc.writer()->WriteSample(0, s.Get()));
      written.push_back(f);
    }
    for (uint32_t i = 0; i < per; ++i)
      sound[size_t(i) * 2] = sound[size_t(i) * 2 + 1] =
          f >= kFlash && f < kFlash + 10 ? float(0.5 * std::sin(6.283185307179586 * 1000 * double(i) / kRate)) : 0.0f;
    HR(enc.write_audio(0, int64_t(f) * per, sound));
    Sleep(1);
  }
  return S_OK;
}

// When the white picture and the tone start in `path`, and where its video ends, ms; -1: not there.
HRESULT flash_and_tone(const std::wstring& path, double& flash, double& tone, double& end) {
  flash = tone = end = -1;
  for (const bool video : {true, false}) {
    const DWORD stream = DWORD(video ? MF_SOURCE_READER_FIRST_VIDEO_STREAM : MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    ComPtr<IMFSourceReader> r;
    HR(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &r));
    r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    r->SetStreamSelection(stream, TRUE);
    ComPtr<IMFMediaType> want;
    HR(MFCreateMediaType(&want));
    want->SetGUID(MF_MT_MAJOR_TYPE, video ? MFMediaType_Video : MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, video ? MFVideoFormat_NV12 : MFAudioFormat_Float);
    HR(r->SetCurrentMediaType(stream, nullptr, want.Get()));
    for (;;) {
      DWORD flags = 0;
      LONGLONG at = 0, length = 0;
      ComPtr<IMFSample> s;
      HR(r->ReadSample(stream, 0, nullptr, &flags, &at, &s));
      if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) break;
      if (!s) continue;
      s->GetSampleDuration(&length);
      ComPtr<IMFMediaBuffer> buf;
      HR(s->ConvertToContiguousBuffer(&buf));
      BYTE* p = nullptr;
      DWORD n = 0;
      HR(buf->Lock(&p, nullptr, &n));
      if (video) {
        if (flash < 0 && p[size_t(kW) * kH / 2] > 150) flash = double(at) / 1e4;
        end = double(at + length) / 1e4;
      } else if (tone < 0) {
        const float* f = reinterpret_cast<const float*>(p);
        for (size_t i = 0; i < n / sizeof(float) && tone < 0; ++i)
          if (std::fabs(f[i]) > 0.1f) tone = double(at) / 1e4 + double(i / 2) * 1000 / kRate;
      }
      buf->Unlock();
    }
  }
  return S_OK;
}

HRESULT gaps_run(Source& e, const std::wstring& dir, bool correct) {
  constexpr double frame = 1000.0 / kFps;
  const javil::EncodeChoice want{{int(kW), int(kH)}, int(kFps), 15};
  javil::video::EncoderOptions opt;
  opt.allow_software = false;
  opt.gop_seconds = 1;
  bool stepped = false;
  {
    ComPtr<RingStream> ring;
    HR(javil::replay::create_ring_stream(dir, 30.0, 10.0, ~uint64_t(0), ring));
    if (correct) opt.times = std::make_shared<javil::PictureTimes>();
    ring->set_picture_times(opt.times);
    std::vector<int> written;
    {
      javil::video::Encoder enc;
      javil::video::EncoderTarget target;
      target.fragmented = ring.Get();
      HR(enc.open(e.gpu, target, want.out, want, 1, opt, stepped));
      HR(write_with_gaps(e, enc, opt.times.get(), written));
      enc.abandon();
    }
    const Snapshot s = ring->begin_save();
    size_t pictures = 0;
    for (const auto& path : s.piece_paths) {
      const auto data = read_file(path);
      for (size_t pos = 0; pos + 8 <= data.size();) {
        const auto frag = javil::fmp4::parse_moof(data.data() + pos, data.size() - pos, pos);
        if (!frag) break;
        for (const auto& t : frag->tracks)
          if (t.track_id == s.video_track_id) pictures += t.sample_sizes.size();
        pos += size_t(frag->moof_size + frag->mdat_size);
      }
    }
    const double length = kept_seconds(s, true) * 1000;
    const double due = pictures && pictures <= written.size() ? (written[pictures - 1] + 1) * frame : -1;
    const std::wstring out = dir + L"\\gaps.mp4";
    const auto res = javil::replay::join(s, 25ull * s.ring.video_timescale(), 20ull * s.ring.video_timescale(), dir, out, {}, {});
    ring->end_save();
    double flash = -1, tone = -1, end = -1;
    if (SUCCEEDED(res.hr)) HR(flash_and_tone(out, flash, tone, end));
    const bool ok = SUCCEEDED(res.hr) && std::fabs(length - due) <= frame && flash >= 0 && tone >= 0 &&
                    std::fabs(flash - tone) <= frame;
    std::printf("gaps: %zu pictures last %.0f ms, by their numbers %.0f; in the saved replay the white picture is at %.1f ms "
                "and its tone at %.1f %s\n", pictures, length, due, flash, tone, ok ? "ok" : "FAIL");
    if (!ok) g_ok = false;
    DeleteFileW(out.c_str());
    ring->delete_all();
  }
  {  // a recording: another writer, which is given no times
    const std::wstring path = dir + L"\\recording.mp4";
    std::vector<int> written;
    javil::video::EncoderTarget target;
    target.path = path;
    opt.times = nullptr;
    opt.gop_seconds = 0;
    javil::video::Encoder enc;
    HR(enc.open(e.gpu, target, want.out, want, 1, opt, stepped));
    HR(write_with_gaps(e, enc, nullptr, written));
    HR(enc.finalize());
    double flash = -1, tone = -1, end = -1;
    HR(flash_and_tone(path, flash, tone, end));
    const bool ok = std::fabs(end - kGapFrames * frame) <= frame && std::fabs(flash - tone) <= frame && tone >= 0;
    std::printf("recording: %.0f ms, by the numbers %.0f; white at %.1f ms, its tone at %.1f %s\n", end, kGapFrames * frame,
                flash, tone, ok ? "ok" : "FAIL");
    if (!ok) g_ok = false;
    DeleteFileW(path.c_str());
  }
  return S_OK;
}

HRESULT gaps_probe(bool correct) {
  const std::wstring dir = probe_dir();
  CreateDirectoryW(dir.c_str(), nullptr);
  empty_dir(dir);
  Source e;
  HR(make_source(e));
  for (int i = 0; i < (correct ? 3 : 1); ++i) HR(gaps_run(e, dir, correct));
  RemoveDirectoryW(dir.c_str());
  check(!exists(dir), "probe directory removed");
  return S_OK;
}

// Every file directly in `dir` (the --big folder is the probe's own).
void delete_files(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

HRESULT big_probe() {
  const std::wstring dir = probe_dir() + L"-big";
  CreateDirectoryW(dir.c_str(), nullptr);
  delete_files(dir);
  HRESULT hr;
  {
    Source e;
    hr = make_source(e);
    if (SUCCEEDED(hr)) hr = big_run(e, dir);
  }
  delete_files(dir);  // also after a failure part way
  RemoveDirectoryW(dir.c_str());
  check(!exists(dir), "big: directory removed");
  if (FAILED(hr)) std::printf("big: FAIL hr=0x%08lx\n", static_cast<unsigned long>(hr));
  return hr;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  const bool save = argc > 1 && std::wstring(argv[1]) == L"--save";
  const bool big = argc > 1 && std::wstring(argv[1]) == L"--big";
  const bool gaps = argc > 1 && std::wstring(argv[1]) == L"--gaps";
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
  if (FAILED(MFStartup(MF_VERSION))) return 1;
  const HRESULT hr = gaps ? gaps_probe(argc < 3 || std::wstring(argv[2]) != L"--off") : big ? big_probe() : save ? save_probe() : probe();
  MFShutdown();
  CoUninitialize();
  if (FAILED(hr)) return 1;
  return g_ok ? 0 : 1;
}
