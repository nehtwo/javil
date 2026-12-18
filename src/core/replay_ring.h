#pragma once
// Pure bookkeeping of the replay buffer's pieces and the cut taken from them. No file I/O, no Win32.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace javil {

struct ReplayPiece {
  uint64_t start = 0;  // virtual stream offset of its first byte (always a moof start)
  uint64_t bytes = 0;  // complete fragments only
  std::vector<uint64_t> video_dur;               // per fragment, in track timescale
  std::vector<std::vector<uint64_t>> audio_dur;  // per fragment: one duration per sound track, in track order
  std::vector<uint64_t> frag_offset, frag_bytes; // per fragment, parallel to video_dur
  uint64_t video_total() const;
  std::vector<uint64_t> audio_total() const;  // per track; a fragment short of entries counts 0 for the rest
};

class ReplayRing {
 public:
  ReplayRing(uint32_t video_timescale, uint64_t keep_video_units, uint64_t piece_video_units);
  // A complete fragment was written at `offset`. True when it starts a new piece (the current one reached
  // piece_video_units). The first fragment always starts piece 0.
  bool add_fragment(uint64_t offset, uint64_t bytes, uint64_t video_dur, const std::vector<uint64_t>& audio_dur);
  // Pieces to delete now: the oldest ones while the rest (excluding the live piece) still cover keep_video_units.
  // Returns nothing while held. Returned pieces are removed from the ring.
  std::vector<ReplayPiece> evict();
  // Removes and returns the oldest piece regardless of keep (for a byte cap). Nothing while held or when only the
  // live piece is left.
  std::optional<ReplayPiece> evict_oldest();
  // Undoes the last add_fragment (its bytes never reached disk). A piece left without fragments is removed.
  void drop_last_fragment();
  void hold(bool on);  // while a save copies pieces
  const std::deque<ReplayPiece>& pieces() const { return pieces_; }
  uint64_t evicted_video() const { return evicted_video_; }
  const std::vector<uint64_t>& evicted_audio() const { return evicted_audio_; }  // per track
  uint32_t video_timescale() const { return timescale_; }

 private:
  uint32_t timescale_;
  uint64_t keep_, piece_;
  std::deque<ReplayPiece> pieces_;
  bool held_ = false;
  uint64_t evicted_video_ = 0;
  std::vector<uint64_t> evicted_audio_;
};

struct ReplayCut {
  size_t first_piece = 0;                        // index into pieces()
  uint64_t start_offset = 0;                     // virtual offset of the first fragment taken
  uint64_t end_offset = 0;                       // one past the last complete fragment
  uint64_t skipped_video = 0;                    // track-time before start_offset in the stream (for rebasing)
  std::vector<uint64_t> skipped_audio;           // the same per sound track
};

// The fragments covering the last `want_video_units` (or everything kept, if less), aligned to fragment starts.
// Pass ring.evicted_video()/evicted_audio() as the two *_before_first_piece arguments.
ReplayCut plan_cut(const ReplayRing& ring, uint64_t want_video_units, uint64_t stream_video_before_first_piece,
                   const std::vector<uint64_t>& stream_audio_before_first_piece);

// Where a saved clip starts, so it is never shorter than `target` while the cut allows: the last of `idr_times`
// (ascending keyframe times) at or before `end - target`, else the first one. -1 when there is none. Any time unit;
// a negative or huge `target` takes the first keyframe.
int64_t clip_start(const std::vector<int64_t>& idr_times, int64_t end, int64_t target);

}  // namespace javil
