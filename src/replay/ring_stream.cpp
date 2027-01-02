#include "replay/ring_stream.h"

#include <mfapi.h>
#include <mferror.h>

#include <cmath>
#include <utility>

#include "core/failure_log.h"
#include "core/fmp4.h"

namespace javil::replay {

namespace {

constexpr uint32_t fcc(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]);
}

// A fragment is about 0.3 s; a box or header this large means a broken box size.
constexpr uint64_t kMaxPending = uint64_t(256) << 20;

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// False when the box header at p (n bytes readable) declares an impossible size. True while it cannot tell yet.
bool plausible_box(const uint8_t* p, size_t n) {
  if (n < 8) return true;
  uint64_t size = rd32(p), header = 8;
  if (size == 1) {
    if (n < 16) return true;
    size = uint64_t(rd32(p + 8)) << 32 | rd32(p + 12);
    header = 16;
  }
  return size >= header && size <= kMaxPending;
}

// Carries the byte count of a BeginWrite to its EndWrite.
// {6B1F3C2A-8D4E-4F57-9A61-2C7E5B0D93A4}
constexpr GUID kWrittenBytes = {0x6b1f3c2a, 0x8d4e, 0x4f57, {0x9a, 0x61, 0x2c, 0x7e, 0x5b, 0x0d, 0x93, 0xa4}};

HRESULT last_error() {
  const DWORD e = GetLastError();
  return e ? HRESULT_FROM_WIN32(e) : E_FAIL;
}

HRESULT write_all(HANDLE file, const uint8_t* data, uint64_t size) {
  while (size > 0) {
    const DWORD chunk = DWORD(size > (1u << 30) ? (1u << 30) : size);
    DWORD done = 0;
    if (!WriteFile(file, data, chunk, &done, nullptr)) return last_error();
    if (done != chunk) return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
    data += done;
    size -= done;
  }
  return S_OK;
}

}  // namespace

RingStream::~RingStream() { close_piece(); }

HRESULT RingStream::RuntimeClassInitialize(const std::wstring& dir, double keep_seconds, double piece_seconds,
                                           uint64_t max_bytes) {
  if (dir.empty() || !(keep_seconds > 0) || !(piece_seconds > 0)) return E_INVALIDARG;
  if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return last_error();
  dir_ = dir;
  keep_seconds_ = keep_seconds;
  piece_seconds_ = piece_seconds;
  max_bytes_ = max_bytes;
  return S_OK;
}

std::wstring RingStream::header_path() const { return dir_ + L"\\header.bin"; }

void RingStream::close_piece() {
  if (piece_file_ != INVALID_HANDLE_VALUE) {
    CloseHandle(piece_file_);
    piece_file_ = INVALID_HANDLE_VALUE;
  }
}

// ---- ingest ----

HRESULT RingStream::append(const BYTE* data, ULONG size) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (FAILED(error_)) return error_;
  if (closed_) return MF_E_SHUTDOWN;
  if (size > 0 && !data) return E_POINTER;
  HRESULT hr = S_OK;
  if (pending_.size() + uint64_t(size) > kMaxPending) {
    hr = E_UNEXPECTED;
  } else {
    pending_.insert(pending_.end(), data, data + size);
    position_ += size;
    hr = consume();
  }
  if (FAILED(hr)) {
    error_ = hr;
    close_piece();
  }
  return hr;
}

HRESULT RingStream::consume() {
  const std::vector<fmp4::Box> boxes = fmp4::top_level_boxes(pending_.data(), pending_.size());
  size_t used = 0;
  for (size_t i = 0; i < boxes.size();) {
    const fmp4::Box& b = boxes[i];
    if (!header_done_) {
      if (b.type != fcc("moof")) {
        if (header_.size() + b.size > kMaxPending) return E_UNEXPECTED;
        header_.insert(header_.end(), pending_.begin() + ptrdiff_t(b.offset),
                       pending_.begin() + ptrdiff_t(b.offset + b.size));
        used = size_t(b.offset + b.size);
        ++i;
        continue;
      }
      if (HRESULT hr = finish_header(); FAILED(hr)) return hr;
    }
    // After the header every byte must land in a piece as moof+mdat pairs.
    if (b.type != fcc("moof")) return E_UNEXPECTED;
    if (i + 1 >= boxes.size()) break;  // its mdat is not complete yet
    const fmp4::Box& m = boxes[i + 1];
    if (m.type != fcc("mdat")) return E_UNEXPECTED;
    if (HRESULT hr = add_fragment(pending_.data() + b.offset, b.size, m.size, pending_start_ + b.offset); FAILED(hr))
      return hr;
    used = size_t(m.offset + m.size);
    i += 2;
  }
  // The first box not yet complete: fail now if its declared size cannot be right.
  const uint64_t next = boxes.empty() ? 0 : boxes.back().offset + boxes.back().size;
  if (!plausible_box(pending_.data() + next, size_t(pending_.size() - next))) return E_UNEXPECTED;
  if (used > 0) {
    pending_.erase(pending_.begin(), pending_.begin() + ptrdiff_t(used));
    pending_start_ += used;
  }
  return S_OK;
}

HRESULT RingStream::finish_header() {
  if (header_.empty()) return E_UNEXPECTED;
  timescales_ = fmp4::track_timescales(header_.data(), header_.size());
  for (const auto& [id, handler] : fmp4::track_handlers(header_.data(), header_.size())) {
    if (handler == fcc("vide") && !video_id_) video_id_ = id;
    else if (handler == fcc("soun")) audio_ids_.push_back(id);
  }
  if (!video_id_) return E_UNEXPECTED;
  const auto ts = timescales_.find(video_id_);
  if (ts == timescales_.end() || ts->second == 0) return E_UNEXPECTED;

  HANDLE f = CreateFileW(header_path().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return last_error();
  HRESULT hr = write_all(f, header_.data(), header_.size());
  CloseHandle(f);
  if (FAILED(hr)) return hr;

  const double scale = double(ts->second);
  ring_.emplace(ts->second, uint64_t(std::llround(keep_seconds_ * scale)),
                uint64_t(std::llround(piece_seconds_ * scale)));
  ring_->hold(holds_ > 0);
  header_bytes_ = header_.size();
  if (tap_) {
    for (const auto& [id, scale_of] : timescales_) starts_.push_back({id, 0});
  } else {
    header_.clear();
    header_.shrink_to_fit();
  }
  header_done_ = true;
  return S_OK;
}

// The sink gives the last picture of a fragment one frame's length, even when the next ones were left out. Done before
// anything else looks at the fragment, so the buffer and everything made from it have the right times.
void RingStream::put_lengths_right(uint8_t* moof, size_t n) {
  if (!times_ || times_off_) return;
  const auto frag = fmp4::parse_moof(moof, n, 0);
  if (!frag) return;  // add_fragment says so
  std::vector<uint32_t> sink;
  for (const fmp4::TrackRun& t : frag->tracks)
    if (t.track_id == video_id_) sink.insert(sink.end(), t.sample_durations.begin(), t.sample_durations.end());
  if (sink.empty()) return;
  const uint32_t timescale = timescales_[video_id_];
  if (times_->agrees(sink, timescale) &&
      fmp4::set_durations(moof, n, video_id_, times_->durations(sink.size(), timescale)))
    return;
  times_off_ = true;
  log_failure(L"replay: the encoder's pictures do not match the ones it was given, so their times stay as they are");
}

HRESULT RingStream::add_fragment(uint8_t* moof, uint64_t moof_size, uint64_t mdat_size, uint64_t offset) {
  const uint64_t bytes = moof_size + mdat_size;
  put_lengths_right(moof, size_t(bytes));
  const auto frag = fmp4::parse_moof(moof, size_t(bytes), offset);
  if (!frag) return E_UNEXPECTED;
  uint64_t video = 0;
  std::vector<uint64_t> audio(audio_ids_.size(), 0);  // a track with no trun in this fragment counts 0
  for (const fmp4::TrackRun& t : frag->tracks) {
    if (t.track_id == video_id_) {
      video += t.duration;
      continue;
    }
    for (size_t i = 0; i < audio_ids_.size(); ++i)
      if (t.track_id == audio_ids_[i]) audio[i] += t.duration;
  }
  HRESULT hr = S_OK;
  if (ring_->add_fragment(offset, bytes, video, audio)) {
    close_piece();
    piece_paths_.push_back(dir_ + L"\\piece-" + std::to_wstring(next_piece_++) + L".bin");
    piece_written_ = 0;
    piece_file_ = CreateFileW(piece_paths_.back().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (piece_file_ == INVALID_HANDLE_VALUE) hr = last_error();
  } else if (piece_file_ == INVALID_HANDLE_VALUE) {
    hr = E_UNEXPECTED;
  }
  // Unbuffered by us: once written, a save thread reading the piece sees these bytes.
  if (SUCCEEDED(hr)) hr = write_all(piece_file_, moof, bytes);
  if (FAILED(hr)) {
    // Keep the ring to what is on disk: forget the fragment, cut a partial write off, drop a piece it opened.
    ring_->drop_last_fragment();
    if (piece_paths_.size() > ring_->pieces().size()) {
      close_piece();
      DeleteFileW(piece_paths_.back().c_str());
      piece_paths_.pop_back();
    } else if (piece_file_ != INVALID_HANDLE_VALUE) {
      LARGE_INTEGER at;
      at.QuadPart = LONGLONG(piece_written_);
      if (SetFilePointerEx(piece_file_, at, nullptr, FILE_BEGIN)) SetEndOfFile(piece_file_);
    }
    return hr;
  }
  piece_written_ += bytes;
  evict_now();
  if (tap_) {
    RingFragment f{moof, size_t(bytes), offset, starts_, std::vector<uint64_t>(starts_.size(), 0)};
    for (const fmp4::TrackRun& t : frag->tracks)
      for (size_t i = 0; i < starts_.size(); ++i)
        if (starts_[i].track_id == t.track_id) f.lengths[i] += t.duration;
    for (size_t i = 0; i < starts_.size(); ++i) starts_[i].start += f.lengths[i];
    tap_(header_, f);
  }
  return S_OK;
}

void RingStream::evict_now() {
  if (!ring_) return;
  for (size_t n = ring_->evict().size(); n > 0 && !piece_paths_.empty(); --n) {
    DeleteFileW(piece_paths_.front().c_str());
    piece_paths_.pop_front();
  }
  if (max_bytes_ == 0) return;
  for (;;) {
    uint64_t kept = 0;
    for (const ReplayPiece& p : ring_->pieces()) kept += p.bytes;
    if (kept <= max_bytes_ || !ring_->evict_oldest() || piece_paths_.empty()) break;
    DeleteFileW(piece_paths_.front().c_str());
    piece_paths_.pop_front();
  }
}

// ---- IMFByteStream ----

STDMETHODIMP RingStream::GetCapabilities(DWORD* caps) {
  if (!caps) return E_POINTER;
  *caps = MFBYTESTREAM_IS_WRITABLE | MFBYTESTREAM_IS_SEEKABLE;
  return S_OK;
}

STDMETHODIMP RingStream::GetLength(QWORD* length) {
  if (!length) return E_POINTER;
  std::lock_guard<std::mutex> lock(mutex_);
  *length = position_;
  return S_OK;
}

STDMETHODIMP RingStream::SetLength(QWORD length) {
  std::lock_guard<std::mutex> lock(mutex_);
  return length == position_ ? S_OK : E_NOTIMPL;
}

STDMETHODIMP RingStream::GetCurrentPosition(QWORD* position) {
  if (!position) return E_POINTER;
  std::lock_guard<std::mutex> lock(mutex_);
  *position = position_;
  return S_OK;
}

STDMETHODIMP RingStream::SetCurrentPosition(QWORD position) {
  std::lock_guard<std::mutex> lock(mutex_);
  return position == position_ ? S_OK : E_NOTIMPL;
}

STDMETHODIMP RingStream::IsEndOfStream(BOOL* end) {
  if (!end) return E_POINTER;
  *end = TRUE;  // the position is always the end
  return S_OK;
}

STDMETHODIMP RingStream::Read(BYTE*, ULONG, ULONG* read) {
  if (read) *read = 0;
  return E_NOTIMPL;
}

STDMETHODIMP RingStream::BeginRead(BYTE*, ULONG, IMFAsyncCallback*, IUnknown*) { return E_NOTIMPL; }

STDMETHODIMP RingStream::EndRead(IMFAsyncResult*, ULONG* read) {
  if (read) *read = 0;
  return E_NOTIMPL;
}

STDMETHODIMP RingStream::Write(const BYTE* data, ULONG size, ULONG* written) {
  const HRESULT hr = append(data, size);
  if (written) *written = SUCCEEDED(hr) ? size : 0;
  return hr;
}

STDMETHODIMP RingStream::BeginWrite(const BYTE* data, ULONG size, IMFAsyncCallback* callback, IUnknown* state) {
  if (!callback) return E_POINTER;
  // Everything that can fail before the bytes are taken comes first.
  ComPtr<IMFAttributes> count;
  HRESULT hr = MFCreateAttributes(&count, 1);
  if (SUCCEEDED(hr)) hr = count->SetUINT32(kWrittenBytes, size);
  ComPtr<IMFAsyncResult> result;
  if (SUCCEEDED(hr)) hr = MFCreateAsyncResult(count.Get(), callback, state, &result);
  if (FAILED(hr)) return hr;
  if (FAILED(hr = append(data, size))) return hr;
  // Completed already; the callback runs on a work queue thread.
  result->SetStatus(S_OK);
  if (FAILED(hr = MFInvokeCallback(result.Get()))) {
    std::lock_guard<std::mutex> lock(mutex_);  // the bytes are in, but the sink will never hear: stop here
    if (SUCCEEDED(error_)) error_ = hr;
    close_piece();
  }
  return hr;
}

STDMETHODIMP RingStream::EndWrite(IMFAsyncResult* result, ULONG* written) {
  if (!result || !written) return E_POINTER;
  *written = 0;
  ComPtr<IUnknown> object;
  ComPtr<IMFAttributes> count;
  if (FAILED(result->GetObject(&object)) || FAILED(object.As(&count))) return E_INVALIDARG;
  *written = MFGetAttributeUINT32(count.Get(), kWrittenBytes, 0);
  return result->GetStatus();
}

STDMETHODIMP RingStream::Seek(MFBYTESTREAM_SEEK_ORIGIN origin, LONGLONG offset, DWORD, QWORD* position) {
  std::lock_guard<std::mutex> lock(mutex_);
  const QWORD target = origin == msoBegin ? QWORD(offset) : QWORD(int64_t(position_) + offset);
  if (target != position_) return E_NOTIMPL;
  if (position) *position = position_;
  return S_OK;
}

STDMETHODIMP RingStream::Flush() { return S_OK; }  // every fragment is written as it completes

STDMETHODIMP RingStream::Close() {
  std::lock_guard<std::mutex> lock(mutex_);
  close_piece();
  closed_ = true;
  return S_OK;
}

// ---- save side ----

Snapshot RingStream::begin_save() {
  std::lock_guard<std::mutex> lock(mutex_);
  ++holds_;
  Snapshot s;
  s.error = error_;
  s.header_path = header_path();
  s.header_bytes = header_bytes_;
  s.video_track_id = video_id_;
  s.audio_track_ids = audio_ids_;
  s.timescales = timescales_;
  if (ring_) {
    ring_->hold(true);
    s.ring = *ring_;  // fragments whose write failed were already dropped from it
    s.ring.hold(false);
    s.piece_paths.assign(piece_paths_.begin(), piece_paths_.end());
  }
  return s;
}

void RingStream::end_save() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (holds_ == 0 || --holds_ > 0) return;
  if (delete_pending_) {
    delete_files();
    return;
  }
  if (!ring_) return;
  ring_->hold(false);
  evict_now();
}

bool RingStream::failed() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return FAILED(error_);
}

HRESULT RingStream::error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

void RingStream::delete_all() {
  std::lock_guard<std::mutex> lock(mutex_);
  close_piece();
  closed_ = true;
  if (holds_ > 0) {
    delete_pending_ = true;
    return;
  }
  delete_files();
}

void RingStream::delete_files() {
  delete_pending_ = false;
  DeleteFileW(header_path().c_str());
  for (const std::wstring& p : piece_paths_) DeleteFileW(p.c_str());
  piece_paths_.clear();
  ring_.reset();
  pending_.clear();
}

HRESULT create_ring_stream(const std::wstring& dir, double keep_seconds, double piece_seconds, uint64_t max_bytes,
                           ComPtr<RingStream>& out) {
  out.Reset();
  return Microsoft::WRL::MakeAndInitialize<RingStream>(&out, dir, keep_seconds, piece_seconds, max_bytes);
}

}  // namespace javil::replay
