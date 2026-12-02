#pragma once
// Pure logic of GIF recording and export: sizes, frame pacing, delays, trimming and scaling. No Windows calls.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/resolution.h"

namespace javil {

enum class GifQuality { Low, High };

inline constexpr int kGifMaxSeconds = 30;
inline constexpr int kGifCaptureFps = 15;  // recorded at HIGH's rate; LOW drops frames when it exports
inline constexpr int kGifMaxFrames = kGifMaxSeconds * kGifCaptureFps;
inline constexpr size_t kGifMemoryBudget = size_t(400) << 20;  // stored (compressed) frames

int gif_fps(GifQuality q);        // 10 or 15
int gif_long_side(GifQuality q);  // 640 or 1280
// `src` fitted so its longest side is at most gif_long_side(q), aspect kept, never made bigger, at least 1 x 1.
Size gif_size(Size src, GifQuality q);

// The source frames (recorded at src_fps) to show for frames first..last (inclusive) at out_fps: one index per output
// frame, each the source frame on screen at that output frame's time.
std::vector<int> export_frames(int first, int last, int src_fps, int out_fps);
// Delays in hundredths of a second for `count` frames at `fps`, rounded so they add up to the right total.
std::vector<int> frame_delays_cs(int count, int fps);

struct GifRun {
  int frame;     // source frame index
  int delay_cs;  // how long it shows
  bool operator==(const GifRun&) const = default;
};
// Consecutive frames that `same` says are identical become one frame with their delays added.
std::vector<GifRun> merge_runs(const std::vector<int>& frames, const std::vector<int>& delays,
                               const std::function<bool(int, int)>& same);

// The frame recorded at `ms` since the start (kGifCaptureFps), and the time of frame i in ms.
int frame_at_ms(int64_t ms);
int64_t frame_time_ms(int i);
// "0:04.2" (minutes, seconds, tenths).
std::wstring gif_time(int64_t ms);

// Trim handles kept in 0..count-1 with first <= last.
void clamp_trim(int count, int& first, int& last);

// Area-average scaling of top-down BGRA: `src` is s.w x s.h with `src_stride` pixels per row, `dst` is d.w x d.h.
// The result is opaque.
void scale_bgra(const uint32_t* src, Size s, int src_stride, uint32_t* dst, Size d);

}  // namespace javil
