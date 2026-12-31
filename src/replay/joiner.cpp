#include "replay/joiner.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <vector>

#include "core/failure_log.h"
#include "core/fmp4.h"
#include "core/replay_logic.h"
#include "core/replay_ring.h"
#include "core/track_names.h"

namespace javil::replay {

namespace {

constexpr uint64_t kReadChunk = 4ull << 20;  // fragments are read and written in groups of about this size
constexpr uint32_t kMoof = 0x6d6f6f66;
const HRESULT kBadData = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

HRESULT last_error() {
  const DWORD e = GetLastError();
  return e ? HRESULT_FROM_WIN32(e) : E_FAIL;
}

struct File {
  HANDLE h = INVALID_HANDLE_VALUE;
  File() = default;
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  ~File() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

// Piece files are shared with the ring, which may still append to the live one or wait to delete an evicted one.
HANDLE open_read(const std::wstring& path) {
  return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                     OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
}

HRESULT read_at(HANDLE h, uint64_t at, uint8_t* p, uint64_t n) {
  LARGE_INTEGER pos;
  pos.QuadPart = LONGLONG(at);
  if (!SetFilePointerEx(h, pos, nullptr, FILE_BEGIN)) return last_error();
  while (n > 0) {
    const DWORD want = DWORD(n < kReadChunk ? n : kReadChunk);
    DWORD got = 0;
    if (!ReadFile(h, p, want, &got, nullptr)) return last_error();
    if (got == 0) return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);  // shorter than the ring says
    p += got;
    n -= got;
  }
  return S_OK;
}

HRESULT write_all(HANDLE h, const uint8_t* p, uint64_t n) {
  while (n > 0) {
    const DWORD want = DWORD(n < kReadChunk ? n : kReadChunk);
    DWORD done = 0;
    if (!WriteFile(h, p, want, &done, nullptr)) return last_error();
    if (done == 0) return E_FAIL;
    p += done;
    n -= done;
  }
  return S_OK;
}

// Header + the cut's fragments, each moof shifted so its tfhd base_data_offset points into the cut file.
HRESULT write_cut(const Snapshot& snap, const ReplayCut& cut, const std::wstring& path) {
  std::vector<uint8_t> buf(size_t(snap.header_bytes));
  {
    File header;
    header.h = open_read(snap.header_path);
    if (!header.ok()) return last_error();
    if (HRESULT hr = read_at(header.h, 0, buf.data(), buf.size()); FAILED(hr)) return hr;
  }
  File out;
  out.h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
  if (!out.ok()) return last_error();
  if (HRESULT hr = write_all(out.h, buf.data(), buf.size()); FAILED(hr)) return hr;

  // One delta for all: the fragments stay back to back, the first lands right after the header.
  const int64_t delta = int64_t(snap.header_bytes) - int64_t(cut.start_offset);
  uint64_t expect = cut.start_offset;  // virtual offset of the next fragment to copy
  const auto& pieces = snap.ring.pieces();
  for (size_t pi = cut.first_piece; pi < pieces.size() && expect < cut.end_offset; ++pi) {
    const ReplayPiece& p = pieces[pi];
    const size_t n = p.frag_offset.size();
    size_t k = 0;
    while (k < n && p.frag_offset[k] < expect) ++k;
    if (k == n) continue;
    File in;
    in.h = open_read(snap.piece_paths[pi]);
    if (!in.ok()) return last_error();
    while (k < n && p.frag_offset[k] < cut.end_offset) {
      // A group of whole fragments of about kReadChunk bytes (one fragment if it alone is larger).
      size_t end = k;
      uint64_t total = 0;
      while (end < n && p.frag_offset[end] < cut.end_offset && (end == k || total + p.frag_bytes[end] <= kReadChunk)) {
        if (p.frag_offset[end] != expect + total) return kBadData;  // not back to back
        total += p.frag_bytes[end];
        ++end;
      }
      if (p.frag_offset[k] < p.start) return kBadData;
      buf.resize(size_t(total));
      if (HRESULT hr = read_at(in.h, p.frag_offset[k] - p.start, buf.data(), total); FAILED(hr)) return hr;
      uint64_t at = 0;
      for (size_t j = k; j < end; ++j) {
        uint8_t* frag = buf.data() + at;
        const auto boxes = fmp4::top_level_boxes(frag, size_t(p.frag_bytes[j]));
        if (boxes.empty() || boxes[0].type != kMoof || boxes[0].offset != 0) return kBadData;
        if (!fmp4::shift_offsets(frag, size_t(boxes[0].size), delta)) return kBadData;
        at += p.frag_bytes[j];
      }
      if (HRESULT hr = write_all(out.h, buf.data(), total); FAILED(hr)) return hr;
      expect += total;
      k = end;
    }
  }
  return expect == cut.end_offset ? S_OK : kBadData;
}

// Track units to 100 ns without overflowing for long streams.
LONGLONG to_hns(uint64_t units, uint32_t timescale) {
  return LONGLONG(units / timescale * 10'000'000 + units % timescale * 10'000'000 / timescale);
}

bool has_idr(IMFSample* s) {
  ComPtr<IMFMediaBuffer> buf;
  if (FAILED(s->ConvertToContiguousBuffer(&buf))) return false;
  BYTE* p = nullptr;
  DWORD n = 0;
  if (FAILED(buf->Lock(&p, nullptr, &n))) return false;
  const bool idr = fmp4::sample_has_idr(p, n);
  buf->Unlock();
  return idr;
}

struct Track {
  DWORD in = 0, out = 0;
  bool video = false, ended = false;
  LONGLONG skip = 0;  // stream time before the cut, added back to the reader's times
};

struct Pending {
  Track* track;
  ComPtr<IMFSample> sample;
  LONGLONG time;
};

// First pass over the cut, video only and not decoded: the stream times (skip added) of the samples holding an IDR,
// ascending, and where the video ends.
HRESULT scan_keyframes(const std::wstring& cut_path, LONGLONG skip_video, std::vector<int64_t>& idrs, int64_t& end) {
  HRESULT hr;
  ComPtr<IMFAttributes> ra;
  if (FAILED(hr = MFCreateAttributes(&ra, 1))) return hr;
  ra->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);
  ComPtr<IMFSourceReader> reader;
  if (FAILED(hr = MFCreateSourceReaderFromURL(cut_path.c_str(), ra.Get(), &reader))) return hr;
  const DWORD vs = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
  if (FAILED(hr = reader->SetStreamSelection(vs, TRUE))) return hr;
  ComPtr<IMFMediaType> native;
  if (FAILED(hr = reader->GetNativeMediaType(vs, 0, &native))) return hr;
  if (FAILED(hr = reader->SetCurrentMediaType(vs, nullptr, native.Get()))) return hr;
  idrs.clear();
  end = 0;
  for (;;) {
    DWORD flags = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> s;
    if (FAILED(hr = reader->ReadSample(vs, 0, nullptr, &flags, &ts, &s))) return hr;
    if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return S_OK;
    if (!s) continue;
    const LONGLONG time = ts + skip_video;
    LONGLONG dur = 0;
    s->GetSampleDuration(&dur);
    if (time + dur > end) end = time + dur;
    if (has_idr(s.Get()) && (idrs.empty() || time > idrs.back())) idrs.push_back(time);
  }
}

// Source Reader (native types, no decoder) -> MP4 Sink Writer (same types, no encoder), starting at the IDR at stream
// time `start_at` (skip added). `sound_tracks` is how many the clip has. Every COM object is released on return, so both files can be deleted or renamed
// afterwards.
HRESULT remux(const std::wstring& cut_path, const std::wstring& part_path, LONGLONG skip_video,
              const std::vector<LONGLONG>& skip_audio, LONGLONG start_at, int64_t& video_end,
              size_t& sound_tracks) {
  HRESULT hr;
  ComPtr<IMFAttributes> ra;
  if (FAILED(hr = MFCreateAttributes(&ra, 1))) return hr;
  ra->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);
  ComPtr<IMFSourceReader> reader;
  if (FAILED(hr = MFCreateSourceReaderFromURL(cut_path.c_str(), ra.Get(), &reader))) return hr;
  reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);

  ComPtr<IMFAttributes> wa;
  if (FAILED(hr = MFCreateAttributes(&wa, 3))) return hr;
  wa->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
  wa->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);
  wa->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
  ComPtr<IMFSinkWriter> writer;
  if (FAILED(hr = MFCreateSinkWriterFromURL(part_path.c_str(), nullptr, wa.Get(), &writer))) return hr;

  // The Source Reader lists the traks of the MPEG-4 file in REVERSE moov order (the last trak is index 0), and the moov
  // lists them by ascending track id: video, then the sound tracks mix first. Walking the reader streams backwards
  // gives the moov order, so audio stream k there takes skip_audio[k] and is added to the clip in that order.
  struct Native {
    DWORD index;
    ComPtr<IMFMediaType> type;
    bool video;
  };
  std::vector<Native> natives;
  for (DWORD i = 0;; ++i) {
    ComPtr<IMFMediaType> type;
    if (FAILED(reader->GetNativeMediaType(i, 0, &type))) break;
    GUID major{};
    type->GetMajorType(&major);
    if (major == MFMediaType_Video || major == MFMediaType_Audio)
      natives.push_back({i, type, major == MFMediaType_Video});
  }
  // The reader's order is undocumented, so read it from where the video sits: last means reversed (as seen), first
  // means moov order already; video anywhere else, or none, is an order we cannot map to tracks.
  if (natives.empty()) return E_FAIL;
  if (natives.back().video) std::reverse(natives.begin(), natives.end());
  else if (!natives.front().video) return E_FAIL;
  std::vector<Track> tracks;
  bool have_video = false;
  size_t audio_streams = 0;  // audio streams met so far, in moov order
  for (const Native& n : natives) {
    LONGLONG skip = skip_video;
    if (n.video) {
      if (have_video) continue;
      have_video = true;
    } else {
      if (audio_streams >= skip_audio.size()) continue;  // a stream with no skip: not a track of this cut
      skip = skip_audio[audio_streams++];
    }
    Track t;
    t.in = n.index;
    t.video = n.video;
    t.skip = skip;
    if (FAILED(hr = reader->SetStreamSelection(n.index, TRUE))) return hr;
    if (FAILED(hr = reader->SetCurrentMediaType(n.index, nullptr, n.type.Get()))) return hr;
    if (FAILED(hr = writer->AddStream(n.type.Get(), &t.out))) return hr;
    if (FAILED(hr = writer->SetInputMediaType(t.out, n.type.Get(), nullptr))) return hr;
    tracks.push_back(t);
  }
  if (!have_video) return kBadData;
  sound_tracks = audio_streams;
  if (FAILED(hr = writer->BeginWriting())) return hr;

  bool started = false;
  LONGLONG base = 0;
  video_end = 0;
  std::deque<Pending> pending;  // audio read before the first IDR, in time order
  // `idr` sets the video sample's CleanPoint: the trun flags it copies from mark every fragment's first sample.
  auto write = [&](Track& t, IMFSample* s, LONGLONG time, bool idr) {
    s->SetSampleTime(time - base);
    if (t.video) s->SetUINT32(MFSampleExtension_CleanPoint, idr ? TRUE : FALSE);
    UINT64 dts = 0;
    if (SUCCEEDED(s->GetUINT64(MFSampleExtension_DecodeTimestamp, &dts)))
      s->SetUINT64(MFSampleExtension_DecodeTimestamp, UINT64(LONGLONG(dts) + t.skip - base));
    if (t.video) {
      LONGLONG dur = 0;
      s->GetSampleDuration(&dur);
      if (time - base + dur > video_end) video_end = time - base + dur;
    }
    return writer->WriteSample(t.out, s);
  };
  size_t ended = 0;
  while (ended < tracks.size()) {
    DWORD index = 0, flags = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> s;
    if (FAILED(hr = reader->ReadSample(DWORD(MF_SOURCE_READER_ANY_STREAM), 0, &index, &flags, &ts, &s))) return hr;
    if (flags & MF_SOURCE_READERF_ERROR) return E_FAIL;
    Track* t = nullptr;
    for (auto& c : tracks)
      if (c.in == index) t = &c;
    if (!t) continue;
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
      if (!t->ended) ++ended;
      t->ended = true;
      continue;
    }
    if (!s) continue;
    const LONGLONG time = ts + t->skip;
    // Sync flags in the trun are not reliable: the sample data says whether this is a keyframe.
    const bool idr = t->video && has_idr(s.Get());
    if (started) {
      if (time >= base && FAILED(hr = write(*t, s.Get(), time, idr))) return hr;
      continue;
    }
    if (!t->video) {
      pending.push_back({t, s, time});
      continue;
    }
    if (!idr || time < start_at) {
      while (!pending.empty() && pending.front().time < time) pending.pop_front();  // before the start
      continue;
    }
    started = true;
    base = time;
    for (auto& p : pending)
      if (p.time >= base && FAILED(hr = write(*p.track, p.sample.Get(), p.time, false))) return hr;
    pending.clear();
    if (FAILED(hr = write(*t, s.Get(), time, true))) return hr;
  }
  if (!started) return kBadData;  // no keyframe in the cut
  return writer->Finalize();
}

}  // namespace

JoinResult join(const Snapshot& snap, uint64_t want_video_units, uint64_t target_video_units,
                const std::wstring& temp_dir, const std::wstring& out_path,
                const std::vector<std::wstring>& names) {
  // Nothing buffered yet (no header, no complete fragment) is ERROR_NO_DATA, unless the stream had failed.
  const HRESULT refused = FAILED(snap.error) ? snap.error : HRESULT_FROM_WIN32(ERROR_NO_DATA);
  const auto& pieces = snap.ring.pieces();
  if (snap.video_track_id == 0 || pieces.empty() || snap.piece_paths.size() != pieces.size() ||
      snap.header_bytes == 0)
    return {refused, 0, 0};
  const ReplayCut cut = plan_cut(snap.ring, want_video_units, snap.ring.evicted_video(), snap.ring.evicted_audio());
  if (cut.end_offset <= cut.start_offset) return {refused, 0, 0};
  const auto vts = snap.timescales.find(snap.video_track_id);
  std::vector<LONGLONG> skip_audio;  // per sound track, ascending track id (= moov order, the reverse of the reader's)
  bool timescales_ok = vts != snap.timescales.end() && vts->second != 0;
  for (size_t i = 0; i < snap.audio_track_ids.size(); ++i) {
    const auto ats = snap.timescales.find(snap.audio_track_ids[i]);
    if (ats == snap.timescales.end() || ats->second == 0) {
      timescales_ok = false;
      break;
    }
    skip_audio.push_back(to_hns(i < cut.skipped_audio.size() ? cut.skipped_audio[i] : 0, ats->second));
  }
  if (!timescales_ok) return {FAILED(snap.error) ? snap.error : E_FAIL, 0, 0};

  // The cut goes beside the buffer and the clip (about the cut's size) to the save folder, both at once: room on both
  // drives, or on the one drive for both, so a short drive fails only this save and the buffer carries on.
  const uint64_t cut_bytes = snap.header_bytes + (cut.end_offset - cut.start_offset);
  const size_t slash = out_path.find_last_of(L"\\/");
  const std::wstring out_dir = slash == std::wstring::npos ? L"." : out_path.substr(0, slash + 1);
  const std::wstring temp_root = temp_dir + L"\\";
  ULARGE_INTEGER save_free{}, buffer_free{};
  if (!GetDiskFreeSpaceExW(out_dir.c_str(), &save_free, nullptr, nullptr)) return {last_error(), 0, 0};
  if (!GetDiskFreeSpaceExW(temp_root.c_str(), &buffer_free, nullptr, nullptr)) return {last_error(), 0, 0};
  wchar_t save_volume[MAX_PATH] = {}, buffer_volume[MAX_PATH] = {};
  const bool same_volume = GetVolumePathNameW(out_dir.c_str(), save_volume, MAX_PATH) &&
                           GetVolumePathNameW(temp_root.c_str(), buffer_volume, MAX_PATH)
                               ? _wcsicmp(save_volume, buffer_volume) == 0
                               : true;  // unknown: assume one drive (the stricter check)
  if (!replay_save_space_ok(buffer_free.QuadPart, save_free.QuadPart, same_volume, cut_bytes))
    return {HRESULT_FROM_WIN32(ERROR_DISK_FULL), 0, 0};

  const std::wstring cut_path = temp_dir + L"\\cut.mp4", part_path = out_path + L".part";
  int64_t video_end = 0;
  size_t sound_tracks = 0;
  const LONGLONG skip_video = to_hns(cut.skipped_video, vts->second);
  // A target past any real length (over ~11 days) means everything: start at the first keyframe.
  const int64_t target = target_video_units / vts->second > 1'000'000 ? INT64_MAX
                                                                       : to_hns(target_video_units, vts->second);
  std::vector<int64_t> idrs;
  int64_t end = 0;
  HRESULT hr = write_cut(snap, cut, cut_path);
  if (SUCCEEDED(hr)) hr = scan_keyframes(cut_path, skip_video, idrs, end);
  const int64_t start_at = clip_start(idrs, end, target);
  if (SUCCEEDED(hr) && start_at < 0) hr = kBadData;  // no keyframe in the cut
  if (SUCCEEDED(hr))
    hr = remux(cut_path, part_path, skip_video, skip_audio, start_at, video_end, sound_tracks);
  DeleteFileW(cut_path.c_str());
  // The clip is whole without its track names, so failing to add them is only logged.
  if (SUCCEEDED(hr) && sound_tracks > 0 && names.size() == sound_tracks && !append_track_names(part_path, names))
    log_failure(L"replay: the sound track names could not be added");
  uint64_t bytes = 0;
  if (SUCCEEDED(hr)) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (GetFileAttributesExW(part_path.c_str(), GetFileExInfoStandard, &a))
      bytes = uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow;
    else
      hr = last_error();
  }
  if (SUCCEEDED(hr) && !MoveFileExW(part_path.c_str(), out_path.c_str(), MOVEFILE_WRITE_THROUGH)) hr = last_error();
  if (FAILED(hr)) {
    DeleteFileW(part_path.c_str());
    return {hr, 0, 0};
  }
  return {S_OK, video_end / 10'000, bytes};
}

}  // namespace javil::replay
