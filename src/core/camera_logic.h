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

std::wstring_view camera_aspect_label(CameraAspect a);  // "16:9" "4:3" "1:1"
std::wstring_view camera_size_label(CameraSize s);      // "SMALL" "MEDIUM" "LARGE"
std::wstring_view camera_corner_label(CameraCorner c);  // "TOP LEFT" ...
std::wstring camera_res_label(int w, int h);            // "1280 x 720"
std::wstring camera_test_line(int w, int h, double fps);  // "1280 x 720  30 FPS"

}  // namespace javil
