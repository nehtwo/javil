// javil_replay_probe: feeds 60 s of synthetic 720p30 frames and silence through the fragmented MP4 sink into a
// RingStream (keep 20 s, pieces of 10 s) and checks what it keeps; then a short run with a 1-byte cap. Synthetic
// frames only, never the screen. Works in %TEMP%\javil-tests\replay-probe\ and deletes it at the end.
// Prints `pieces=<n> kept>=20.0s ok` (n is 3 or 4), `cap pieces=1 ok` and a line for raw-write checks; exit code 0
// when every check passes.
#include <windows.h>

#include <codecapi.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <strmif.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "replay/ring_stream.h"

using Microsoft::WRL::ComPtr;
using javil::replay::RingStream;
using javil::replay::Snapshot;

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

void set_video(IMFMediaType* t, const GUID& subtype) {
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  t->SetGUID(MF_MT_SUBTYPE, subtype);
  t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  MFSetAttributeSize(t, MF_MT_FRAME_SIZE, kW, kH);
  MFSetAttributeRatio(t, MF_MT_FRAME_RATE, kFps, 1);
  MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
}

void set_audio(IMFMediaType* t, const GUID& subtype) {
  t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  t->SetGUID(MF_MT_SUBTYPE, subtype);
  t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
  t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
  t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
}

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
  check(s.video_track_id != 0 && s.audio_track_id != 0 && s.video_track_id != s.audio_track_id, "track ids");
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

struct Encoder {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<IMFDXGIDeviceManager> manager;
  std::vector<ComPtr<ID3D11Texture2D>> pool;
  std::vector<uint8_t> nv12;
};

HRESULT make_encoder(Encoder& e) {
  HR(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                       D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                       D3D11_SDK_VERSION, &e.device, nullptr, &e.context));
  ComPtr<ID3D10Multithread> mt;
  if (SUCCEEDED(e.context.As(&mt))) mt->SetMultithreadProtected(TRUE);
  UINT token = 0;
  HR(MFCreateDXGIDeviceManager(&token, &e.manager));
  HR(e.manager->ResetDevice(e.device.Get(), token));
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
  for (auto& t : e.pool) HR(e.device->CreateTexture2D(&td, nullptr, &t));
  e.nv12.resize(size_t(kW) * kH * 3 / 2);
  return S_OK;
}

// A moving diagonal pattern with a little noise, so the encoder has something to spend bits on.
void fill_frame(Encoder& e, ID3D11Texture2D* tex, uint32_t frame) {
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
  e.context->UpdateSubresource(tex, 0, nullptr, e.nv12.data(), kW, 0);
}

// Runs `seconds` of content into `ring`. At `hold_at` seconds (if > 0) takes a snapshot, keeps writing for 10 s
// while held, checks no snapshot file went away, then ends the save and checks eviction caught up.
HRESULT run(Encoder& e, RingStream* ring, uint32_t seconds, uint32_t hold_at) {
  ComPtr<IMFMediaType> vout, aout, vin, ain;
  HR(MFCreateMediaType(&vout));
  set_video(vout.Get(), MFVideoFormat_H264);
  vout->SetUINT32(MF_MT_AVG_BITRATE, 8000000);
  vout->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
  HR(MFCreateMediaType(&aout));
  set_audio(aout.Get(), MFAudioFormat_AAC);
  aout->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
  ComPtr<IMFMediaSink> sink;
  HR(MFCreateFMPEG4MediaSink(ring, vout.Get(), aout.Get(), &sink));
  ComPtr<IMFAttributes> attrs;
  HR(MFCreateAttributes(&attrs, 2));
  attrs->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, e.manager.Get());
  attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  ComPtr<IMFSinkWriter> writer;
  HR(MFCreateSinkWriterFromMediaSink(sink.Get(), attrs.Get(), &writer));
  HR(MFCreateMediaType(&vin));
  set_video(vin.Get(), MFVideoFormat_NV12);
  HR(writer->SetInputMediaType(0, vin.Get(), nullptr));
  HR(MFCreateMediaType(&ain));
  set_audio(ain.Get(), MFAudioFormat_PCM);
  ain->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
  ain->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * 4);
  HR(writer->SetInputMediaType(1, ain.Get(), nullptr));
  ComPtr<ICodecAPI> api;
  if (SUCCEEDED(writer->GetServiceForStream(0, GUID_NULL, IID_PPV_ARGS(&api)))) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_UI4;
    v.ulVal = kFps;
    api->SetValue(&CODECAPI_AVEncMPVGOPSize, &v);
  }
  HR(writer->BeginWriting());

  constexpr UINT32 kAudioPerFrame = kRate / kFps;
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
    HR(writer->WriteSample(0, s.Get()));

    ComPtr<IMFMediaBuffer> ab;
    HR(MFCreateMemoryBuffer(kAudioPerFrame * 4, &ab));
    BYTE* p = nullptr;
    ab->Lock(&p, nullptr, nullptr);
    ZeroMemory(p, kAudioPerFrame * 4);
    ab->Unlock();
    ab->SetCurrentLength(kAudioPerFrame * 4);
    ComPtr<IMFSample> as;
    HR(MFCreateSample(&as));
    as->AddBuffer(ab.Get());
    as->SetSampleTime(LONGLONG(f) * kAudioPerFrame * 10'000'000 / kRate);
    as->SetSampleDuration(LONGLONG(kAudioPerFrame) * 10'000'000 / kRate);
    HR(writer->WriteSample(1, as.Get()));
  }
  if (holding) ring->end_save();
  // No Finalize: replay never finalizes (it would seek back). Tear the writer and the sink down.
  writer.Reset();
  api.Reset();
  sink->Shutdown();
  sink.Reset();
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
    DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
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

// Raw writes without an encoder: seeks away from the end are refused, a box other than mdat after a moof fails the
// stream, and the failure sticks.
HRESULT check_raw(const std::wstring& dir) {
  ComPtr<RingStream> ring;
  HR(javil::replay::create_ring_stream(dir, 20.0, 10.0, 0, ring));
  std::vector<uint8_t> tkhd, mdhd, hdlr;
  for (uint32_t v : {0u, 0u, 0u, 1u, 0u, 0u}) be32(tkhd, v);  // version/flags, times, track id 1
  for (uint32_t v : {0u, 0u, 0u, 30000u, 0u, 0u}) be32(mdhd, v);
  for (uint32_t v : {0u, 0u, fcc("vide"), 0u, 0u, 0u}) be32(hdlr, v);
  hdlr.push_back(0);
  const auto trak = box("trak", cat(box("tkhd", tkhd), box("mdia", cat(box("mdhd", mdhd), box("hdlr", hdlr)))));
  const auto header = cat(box("ftyp", std::vector<uint8_t>(8, 0)), box("moov", trak));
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

HRESULT probe() {
  const std::wstring dir = probe_dir();
  CreateDirectoryW(dir.c_str(), nullptr);
  empty_dir(dir);
  Encoder e;
  HR(make_encoder(e));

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
  HR(check_raw(dir));
  RemoveDirectoryW(dir.c_str());
  check(!exists(dir), "probe directory removed");
  return S_OK;
}

}  // namespace

int wmain() {
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
  if (FAILED(MFStartup(MF_VERSION))) return 1;
  const HRESULT hr = probe();
  MFShutdown();
  CoUninitialize();
  if (FAILED(hr)) return 1;
  return g_ok ? 0 : 1;
}
