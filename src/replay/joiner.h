#pragma once
// Turns a ring snapshot into a playable MP4 in the save folder. Replay process only; the caller has started COM and
// Media Foundation.
#include <windows.h>

#include <cstdint>
#include <string>

#include "replay/ring_stream.h"

namespace javil::replay {

struct JoinResult {
  HRESULT hr;
  int64_t duration_ms;  // the written video span
  uint64_t bytes;       // size of the saved file
};

// From a Snapshot: plan_cut for `want_video_units` (the caller adds a GOP to the length it wants, since the clip
// starts at the first keyframe in the cut); write header + the cut's fragments (each moof's offsets shifted by
// header_bytes - start_offset) to `temp_dir\cut.mp4`; find the first video sample with an IDR and drop the video and
// audio before it; remux with a Source Reader (no decoding) into an MP4 Sink Writer (no encoding), times rebased so
// the first IDR is 0 and audio keeps its offset to it. Writes `out_path + L".part"` and renames it to `out_path` after
// Finalize. cut.mp4 is always deleted, the .part on failure. Fails with HRESULT_FROM_WIN32(ERROR_DISK_FULL) and
// writes nothing when the save drive lacks room for the cut (replay_save_space_ok).
// The caller creates out_path's folder first. Video samples are marked as keyframes only where they hold an IDR.
JoinResult join(const Snapshot& snap, uint64_t want_video_units, const std::wstring& temp_dir,
                const std::wstring& out_path);

}  // namespace javil::replay
