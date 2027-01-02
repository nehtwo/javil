#pragma once
// Turns a ring snapshot into a playable MP4 in the save folder. Replay process only; the caller has started COM and
// Media Foundation.
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "replay/ring_stream.h"

namespace javil::replay {

struct JoinResult {
  HRESULT hr;
  int64_t duration_ms;  // the written video span
  uint64_t bytes;       // size of the saved file
};

// From a Snapshot: plan_cut for `want_video_units` (the caller asks for a few seconds more than it needs); write header
// + the cut's fragments (each moof's offsets shifted by header_bytes - start_offset) to `temp_dir\cut.mp4`; scan it for
// IDRs and start at the last one at or before (end of the video - `target_video_units`), or at the first one when none
// is (clip_start), so the clip is never shorter than the target while the cut holds it; drop the video and audio before
// that IDR; remux with a Source Reader (no decoding) into an MP4 Sink Writer (no encoding), times rebased so that IDR
// is 0 and audio keeps its offset to it. Writes `out_path + L".part"` and renames it to `out_path` after Finalize.
// cut.mp4 is always deleted, the .part on failure. Fails with HRESULT_FROM_WIN32(ERROR_DISK_FULL) and writes nothing
// when the buffer and save drives lack room for the cut and the clip (replay_save_space_ok). The caller creates
// out_path's folder first. `names` are the sound tracks' names in file order: written into the clip
// (append_track_names) when there is one for each track, else left out; failing to add them never fails the clip.
// `moments` are marked ones (core/moments.h), ms in the stream: those in the clip are written into it, from its start.
// Video samples are marked as keyframes only where they hold an IDR.
// An empty snapshot (nothing buffered yet) fails with HRESULT_FROM_WIN32(ERROR_NO_DATA), a failed one with its error.
JoinResult join(const Snapshot& snap, uint64_t want_video_units, uint64_t target_video_units,
                const std::wstring& temp_dir, const std::wstring& out_path,
                const std::vector<std::wstring>& names, const std::vector<int64_t>& moments);

}  // namespace javil::replay
