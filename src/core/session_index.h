#pragma once
// The index that turns a session's file, fragments written one after the other, into an ordinary MP4. It is collected
// while the session is recorded, or from the file after a crash. A session can have cuts: each part begins at its first
// keyframe, right where the last one ended. No Media Foundation, no files.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace javil {

struct TrackStart {  // where a track is as a fragment begins, in the track's own units, in replay's stream
  uint32_t track_id;
  uint64_t start;
  bool operator==(const TrackStart&) const = default;
};

class SessionIndex {
 public:
  // Everything before the first moof. False without a video track in it.
  bool begin(const uint8_t* header, size_t n);
  void begin_part();  // the next fragment is the first one after a cut
  // One whole fragment (moof and mdat), as it is at `at` in the session's file: its offsets are places there.
  // `trust_flags`: keyframes from the flags, and the mdat's first 8 bytes are enough; else from the pictures. False, with
  // the index as it was, when it is malformed or has a track that is not in the header or in `starts`.
  bool add(const uint8_t* fragment, size_t n, uint64_t at, const std::vector<TrackStart>& starts, bool trust_flags = false);
  bool flags_wrong() const { return flags_wrong_; }  // a picture and its flag did not agree
  int64_t ms() const;                                // of the video so far
  // A time in replay's stream, in the session's own. Nothing when it is in no part (so far).
  std::optional<int64_t> session_ms(int64_t stream_ms) const;
  std::vector<uint8_t> moov() const;

 private:
  struct Run {
    uint32_t count, value;
  };
  struct Track {
    uint32_t id = 0, timescale = 1;
    bool video = false;
    bool started = false;         // in this part
    std::vector<uint32_t> sizes;  // of each sample
    std::vector<Run> lengths;     // stts
    std::vector<Run> chunks_of;   // stsc: from this chunk on (1 is the first), so many samples each
    std::vector<uint64_t> chunks;
    std::vector<uint32_t> keys;  // 1 is the first sample; the video's only
    uint64_t length = 0;
  };
  struct Part {
    int64_t stream, session;  // its first picture's time in both, in the video's units
  };
  static void add_length(Track& t, uint32_t units);
  static void lengthen_last(Track& t, uint32_t units);
  Track* track(uint32_t id);
  const Track& video() const;

  std::vector<uint8_t> moov_;  // the header's, without its own 8 bytes
  std::vector<Track> tracks_;  // in the header's order
  std::vector<Part> parts_;
  bool waiting_ = true;  // for the part's first keyframe
  bool flags_wrong_ = false;
};

// The 16 bytes that make everything after them, up to `size` bytes with these, one mdat.
std::array<uint8_t, 16> session_mdat(uint64_t size);

}  // namespace javil
