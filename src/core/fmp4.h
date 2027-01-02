#pragma once
// Pure byte parsing of fragmented MP4 (ISO BMFF) boxes. No Media Foundation, no D3D.
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace javil::fmp4 {

struct Box {
  uint32_t type;  // fourcc, big-endian packed: 'moof' == 0x6d6f6f66
  uint64_t offset, size;
  uint32_t header;  // 8, or 16 with a 64-bit size
};

// Top-level boxes fully contained in data[0..n); a trailing partial box is not returned. Handles 64-bit largesize.
std::vector<Box> top_level_boxes(const uint8_t* data, size_t n);

struct TrackRun {
  uint32_t track_id;
  uint64_t base_data_offset;
  uint64_t duration;  // summed sample durations
  std::vector<uint32_t> sample_sizes, sample_durations;
  std::vector<uint32_t> sample_flags;  // 0x10000: not a keyframe
  int32_t data_offset = 0;             // the first run's, from the base
  int runs = 0;                        // 1 in all the sink writes; the samples of more are not one after the other
};
struct Fragment {
  uint64_t moof_offset, moof_size, mdat_size;
  std::vector<TrackRun> tracks;
};

// Parses one moof (data points at its first byte). tfhd flag 0x000001 (base_data_offset) and the trun flags the sink
// writes (0x000f01) are supported. A sample without its own duration takes the tfhd default duration; the trex
// defaults live in the moov and are not available here, so such a sample counts as 0. A sample without its own size
// does not take a tfhd default: its size counts as 0.
// mdat_size is the size of the box right after the moof when its header is inside data[0..n), else 0.
std::optional<Fragment> parse_moof(const uint8_t* data, size_t n, uint64_t moof_offset);

// Adds `delta` (may be negative) to every tfhd base_data_offset in the moof, in place. False if malformed, or if any
// base would go below 0 or past UINT64_MAX (the moof is then left untouched).
bool shift_offsets(uint8_t* moof, size_t n, int64_t delta);

// Gives the samples of `track_id` in the moof these durations, in place: one for each of them. False, and nothing
// changed, when the count is another one, the moof has no such track, or its samples carry no durations of their own.
bool set_durations(uint8_t* moof, size_t n, uint32_t track_id, const std::vector<uint32_t>& durations);

// Timescale per track id from the header's moov (mdhd). Empty if not found.
std::map<uint32_t, uint32_t> track_timescales(const uint8_t* header, size_t n);

// Handler fourcc ('vide', 'soun', ...) per track id from the header's moov (hdlr). Empty if not found.
std::map<uint32_t, uint32_t> track_handlers(const uint8_t* header, size_t n);

// For Annex-B data such as Source Reader output (not the length-prefixed bytes in an mdat): true if the sample has
// a 00 00 01 start code followed by an IDR NAL, i.e. (byte & 0x1f) == 5.
bool sample_has_idr(const uint8_t* sample, size_t n);
// The same for the length-prefixed bytes (4 each) in an mdat.
bool avcc_has_idr(const uint8_t* sample, size_t n);

}  // namespace javil::fmp4
