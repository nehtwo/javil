#pragma once
// The replay buffer on disk: an IMFByteStream the fragmented MP4 sink writes into. Replay process only.
#include <windows.h>

#include <mfidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/picture_times.h"
#include "core/replay_ring.h"
#include "core/session_index.h"  // TrackStart

namespace javil::replay {

using Microsoft::WRL::ComPtr;

// What a save needs, taken under the lock. The live ring stays held until end_save(), so none of these files is
// deleted meanwhile; the live piece keeps growing past the bytes recorded here. Every fragment in `ring` is fully on
// disk, also after a write failure (`error` then says why the stream stopped).
struct Snapshot {
  HRESULT error = S_OK;
  std::wstring header_path;
  uint64_t header_bytes = 0;
  std::vector<std::wstring> piece_paths;  // piece_paths[i] is ring.pieces()[i]
  ReplayRing ring{1, 0, 0};               // empty until the header is complete
  uint32_t video_track_id = 0;
  std::vector<uint32_t> audio_track_ids;             // every sound track, ascending; empty when there is no sound
  std::map<uint32_t, uint32_t> timescales;           // track id -> timescale
};

// A fragment as it came out of the encoder, with its times put right.
struct RingFragment {
  const uint8_t* data;  // moof and mdat; only during the call
  size_t size;
  uint64_t offset;                  // in the stream
  std::vector<TrackStart> starts;   // every track, where it is as the fragment begins
  std::vector<uint64_t> lengths;    // and how much of it is in here
};

// Write-only, append-only. Seek/SetCurrentPosition to the current position succeed, anything else returns E_NOTIMPL
// (the sink seeks only in Finalize, which replay never calls). Incoming bytes are buffered until whole top-level boxes
// are present; the header (everything before the first moof) goes to `dir\header.bin`, each moof+mdat pair to the
// current piece file `dir\piece-<n>.bin`, so piece byte i is virtual offset piece.start + i. Pieces evicted by the
// ring (keep time) or by the byte cap are deleted. Thread-safe: the sink thread writes, the save thread snapshots.
// A write failure is sticky: failed() turns true and every later Write/BeginWrite returns error(). A malformed box
// (size 0, below its header, or larger than any fragment can be) fails the stream as soon as its header is readable.
class RingStream
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IMFByteStream> {
 public:
  RingStream() = default;
  ~RingStream();
  HRESULT RuntimeClassInitialize(const std::wstring& dir, double keep_seconds, double piece_seconds,
                                 uint64_t max_bytes);

  // When the pictures were taken, for their lengths in the stream (picture_times.h). Before the first write; without it
  // they stay as the sink wrote them.
  void set_picture_times(std::shared_ptr<PictureTimes> times) { times_ = std::move(times); }

  // Gets everything before the first fragment, and each fragment once it is in its piece. Called under the stream's lock:
  // it must not wait, or call the stream. Before the first write.
  void set_tap(std::function<void(const std::vector<uint8_t>& header, const RingFragment&)> tap) { tap_ = std::move(tap); }

  // IMFByteStream
  STDMETHODIMP GetCapabilities(DWORD* caps) override;
  STDMETHODIMP GetLength(QWORD* length) override;
  STDMETHODIMP SetLength(QWORD length) override;
  STDMETHODIMP GetCurrentPosition(QWORD* position) override;
  STDMETHODIMP SetCurrentPosition(QWORD position) override;
  STDMETHODIMP IsEndOfStream(BOOL* end) override;
  STDMETHODIMP Read(BYTE* buffer, ULONG size, ULONG* read) override;
  STDMETHODIMP BeginRead(BYTE* buffer, ULONG size, IMFAsyncCallback* callback, IUnknown* state) override;
  STDMETHODIMP EndRead(IMFAsyncResult* result, ULONG* read) override;
  STDMETHODIMP Write(const BYTE* data, ULONG size, ULONG* written) override;
  STDMETHODIMP BeginWrite(const BYTE* data, ULONG size, IMFAsyncCallback* callback, IUnknown* state) override;
  STDMETHODIMP EndWrite(IMFAsyncResult* result, ULONG* written) override;
  STDMETHODIMP Seek(MFBYTESTREAM_SEEK_ORIGIN origin, LONGLONG offset, DWORD flags, QWORD* position) override;
  STDMETHODIMP Flush() override;
  STDMETHODIMP Close() override;

  Snapshot begin_save();  // holds eviction; pairs nest
  void end_save();        // the last one releases it and catches up
  bool failed() const;
  HRESULT error() const;
  // Closes the files and deletes the header and every kept piece (at stop). Meant for when no save holds a snapshot;
  // while one does, the deletion waits for the last end_save().
  void delete_all();

 private:
  HRESULT append(const BYTE* data, ULONG size);
  HRESULT consume();
  HRESULT finish_header();
  HRESULT add_fragment(uint8_t* moof, uint64_t moof_size, uint64_t mdat_size, uint64_t offset);
  void put_lengths_right(uint8_t* moof, size_t n);
  void evict_now();
  void delete_files();
  void close_piece();
  std::wstring header_path() const;

  mutable std::mutex mutex_;
  std::wstring dir_;
  double keep_seconds_ = 0, piece_seconds_ = 0;
  uint64_t max_bytes_ = 0;  // 0: no cap
  uint64_t position_ = 0;   // virtual position == length (append-only)
  std::vector<uint8_t> pending_;  // bytes not yet in a complete box
  uint64_t pending_start_ = 0;    // virtual offset of pending_[0]
  std::vector<uint8_t> header_;  // kept only for the tap once it is written
  bool header_done_ = false;
  uint64_t header_bytes_ = 0;
  std::optional<ReplayRing> ring_;
  std::deque<std::wstring> piece_paths_;  // parallel to ring_->pieces()
  HANDLE piece_file_ = INVALID_HANDLE_VALUE;
  uint64_t piece_written_ = 0;  // bytes of complete fragments in the live piece file
  uint32_t next_piece_ = 0;
  int holds_ = 0;               // begin_save() calls not yet ended
  bool delete_pending_ = false; // delete_all() while held
  uint32_t video_id_ = 0;
  std::vector<uint32_t> audio_ids_;  // every soun track, ascending id
  std::map<uint32_t, uint32_t> timescales_;
  std::function<void(const std::vector<uint8_t>&, const RingFragment&)> tap_;
  std::vector<TrackStart> starts_;  // for the tap: how much of each track there was so far
  std::shared_ptr<PictureTimes> times_;
  bool times_off_ = false;  // they did not agree with the sink once
  HRESULT error_ = S_OK;
  bool closed_ = false;
};

// keep_seconds: time the ring keeps besides the live piece; piece_seconds: piece length; max_bytes: cap on the kept
// pieces (0 = none); past it the oldest pieces go even if the rest covers less than keep_seconds.
HRESULT create_ring_stream(const std::wstring& dir, double keep_seconds, double piece_seconds, uint64_t max_bytes,
                           ComPtr<RingStream>& out);

}  // namespace javil::replay
