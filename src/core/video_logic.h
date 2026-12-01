#pragma once
// Pure logic of the video pipeline: constant-frame-rate pacing, monitor-to-canvas crops, and the headless
// --record arguments. No D3D, no Media Foundation.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/resolution.h"
#include "core/selection.h"

namespace javil {

// Tick k is due at qpc_start + k * freq / fps. Ticks before qpc_start are -1.
int64_t tick_at(int64_t qpc_now, int64_t qpc_start, int64_t freq, int fps);
int64_t tick_due_qpc(int64_t tick, int64_t qpc_start, int64_t freq, int fps);
// Media Foundation sample time and duration (100 ns units) of tick k at a constant frame rate.
int64_t tick_time_100ns(int64_t tick, int fps);
int64_t tick_duration_100ns(int fps);
// The pacing thread is at tick `now` and the next unwritten tick is `next` (<= now). Returns the first tick to write:
// `next` while at most `max_repeats` ticks were missed (they repeat the latest frame), else `now` (no backlog).
// max_repeats < 0: no limit.
int64_t catch_up_from(int64_t next, int64_t now, int64_t max_repeats);
// The Warning bit for a failed write (frame blit, WriteSample, the last sound, or Finalize), given its HRESULT and
// whether free space is below the disk-low limit: DiskFull for ERROR_DISK_FULL / ERROR_HANDLE_DISK_FULL or a low
// disk, WriteFailed for any other failure, 0 for success codes (S_FALSE is a skipped tick).
uint32_t write_failure_warning(int32_t hr, bool disk_low);
// An encoder or sink writer refused a choice for what it is (type, size, rate, profile): worth stepping the choice
// down. Any other failure is not about the choice.
bool is_encoder_capability_error(int32_t hr);

// One CopySubresourceRegion: `src` in the monitor frame's texture, `dst` its top-left on the canvas.
struct CanvasCopy {
  RectI src;
  PointI dst;
};
// The part of `target` (virtual-desktop px) that a monitor at `monitor` shows, clamped to the frame texture's size
// (`texture`, which can lag behind a mode change). nullopt when nothing overlaps.
std::optional<CanvasCopy> monitor_copy(RectI monitor, RectI target, Size texture);

// --target <spec>: `monitor:<i>`, `rect:<l>,<t>,<r>,<b>` (virtual-desktop px, r > l, b > t), `window:<hex hwnd>`
// (an optional 0x prefix, non-zero).
struct TargetSpec {
  enum class Kind { Monitor, Rect, Window } kind;
  size_t monitor = 0;
  RectI rect{0, 0, 0, 0};
  uint64_t hwnd = 0;
};
std::optional<TargetSpec> parse_target_spec(std::wstring_view spec);

// The headless recording's result line: `saved=<path> out=<W>x<H> fps=<n> warnings=<hex> audio=<0|1>`.
std::wstring format_record_result(const std::wstring& path, Size out, int fps, uint32_t warnings, bool audio);

}  // namespace javil
