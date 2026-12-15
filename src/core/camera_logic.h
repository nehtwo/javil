#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/resolution.h"
#include "core/settings.h"

namespace javil {

inline constexpr int kCameraTestSeconds = 15;  // how long the settings preview runs
inline constexpr int kCameraMinPx = 16;        // an overlay smaller than this is not drawn
inline constexpr uint64_t kCameraStaleMs = 3000;  // a running camera with no new frame for this long has failed

struct CameraMode {
  int w = 0, h = 0;
  double fps = 0;
};

// Index of the mode to capture with, -1 when there are none. The exact wanted size, else the size whose pixel count is
// closest (the larger on a tie); then the highest frame rate up to 30, else the lowest offered.
int choose_camera_mode(const std::vector<CameraMode>& modes, int want_w, int want_h);
// Distinct sizes, largest area first.
std::vector<Size> camera_resolutions(const std::vector<CameraMode>& modes);
// The centred part of a camera frame with the overlay's aspect; never larger than the frame.
RectI camera_crop(Size cam, CameraAspect a);
// Where the overlay sits on content of this size; empty when it would be under kCameraMinPx.
RectI camera_rect(Size content, CameraAspect a, CameraSize s, CameraCorner c);

enum class CameraState { Off, Opening, Running, NoDevice, Blocked, InUse, Failed };
// The state a camera start reports: S_OK running, S_FALSE still opening, else the failure class.
CameraState camera_state(int32_t hr);
std::wstring_view camera_message(CameraState s);  // the settings preview line; empty when there is nothing to say
// Whether a running camera whose newest frame came at `last_frame_ms` has stopped delivering by `now_ms` (both from
// one millisecond clock): kCameraStaleMs or more without a frame. A clock reading before the frame is not stale.
bool camera_stale(uint64_t last_frame_ms, uint64_t now_ms);
// How long a replay waits before opening a failed or stalled camera again, after `failures` failures in a row: 10 s,
// then 30 s, then 60 s for every later one.
uint64_t camera_retry_delay_ms(int failures);
// A replay opens a failed camera again at most this many times in one run; after that it goes on without it.
inline constexpr int kCameraMaxReopens = 5;
// Whether a camera that has been reopened `reopens` times may be reopened once more.
bool camera_may_reopen(int reopens);
// Whether a locked 2D buffer of `len` bytes holds every byte read from it: rows [top, bottom), bytes [l_byte, r_byte)
// of each, row y starting at `scan0 + pitch * y` (offsets from the buffer's start; a negative pitch is bottom-up).
bool camera_rows_fit(int64_t scan0, int64_t pitch, int top, int bottom, int64_t l_byte, int64_t r_byte, int64_t len);

std::wstring_view camera_aspect_label(CameraAspect a);  // "16:9" "4:3" "1:1"
std::wstring_view camera_size_label(CameraSize s);      // "SMALL" "MEDIUM" "LARGE"
std::wstring_view camera_corner_label(CameraCorner c);  // "TOP LEFT" ...
std::wstring camera_res_label(int w, int h);            // "1280 x 720"
std::wstring camera_test_line(int w, int h, double fps);  // "1280 x 720  30 FPS"

}  // namespace javil
