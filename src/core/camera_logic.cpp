#include "core/camera_logic.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <windows.h>
#include <mferror.h>
#include <winerror.h>

namespace javil {
namespace {

double ratio_of(CameraAspect a) {
  switch (a) {
    case CameraAspect::Standard: return 4.0 / 3.0;
    case CameraAspect::Square: return 1.0;
    default: return 16.0 / 9.0;
  }
}

int rnd(double v) { return (int)std::lround(v); }

}  // namespace

int choose_camera_mode(const std::vector<CameraMode>& modes, int want_w, int want_h) {
  if (modes.empty()) return -1;
  const long long want = (long long)want_w * want_h;
  std::vector<int> cand;
  for (size_t i = 0; i < modes.size(); ++i)
    if (modes[i].w == want_w && modes[i].h == want_h) cand.push_back((int)i);
  if (cand.empty()) {
    long long best_d = -1, best_area = 0;
    for (size_t i = 0; i < modes.size(); ++i) {
      long long area = (long long)modes[i].w * modes[i].h;
      long long d = std::llabs(area - want);
      if (best_d < 0 || d < best_d || (d == best_d && area > best_area)) {
        best_d = d;
        best_area = area;
      }
    }
    for (size_t i = 0; i < modes.size(); ++i)
      if ((long long)modes[i].w * modes[i].h == best_area) cand.push_back((int)i);
  }
  int best = -1;
  for (int i : cand)  // highest fps up to 30 (small slack for 29.97 style rates)
    if (modes[i].fps <= 30.5 && (best < 0 || modes[i].fps > modes[best].fps)) best = i;
  if (best >= 0) return best;
  best = cand[0];
  for (int i : cand)
    if (modes[i].fps < modes[best].fps) best = i;
  return best;
}

std::vector<Size> camera_resolutions(const std::vector<CameraMode>& modes) {
  std::vector<Size> out;
  for (const auto& m : modes) {
    Size s{m.w, m.h};
    if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
  }
  std::stable_sort(out.begin(), out.end(),
                   [](Size a, Size b) { return (long long)a.w * a.h > (long long)b.w * b.h; });
  return out;
}

RectI camera_crop(Size cam, CameraAspect a) {
  double r = ratio_of(a);
  int w = cam.w, h = cam.h;
  int fit_w = rnd(cam.h * r);
  if (fit_w <= cam.w) w = fit_w;
  else h = std::min(cam.h, rnd(cam.w / r));
  int l = (cam.w - w) / 2, t = (cam.h - h) / 2;
  return RectI{l, t, l + w, t + h};
}

RectI camera_rect(Size content, CameraAspect a, CameraSize s, CameraCorner c) {
  if (content.w <= 0 || content.h <= 0) return RectI{};
  double r = ratio_of(a);
  double share = s == CameraSize::Small ? 0.15 : s == CameraSize::Large ? 0.30 : 0.22;
  int h = rnd(content.h * share);
  int w = rnd(h * r);
  int inset = rnd(0.03 * std::min(content.w, content.h));
  if (w > content.w - 2 * inset) {
    w = content.w - 2 * inset;
    h = rnd(w / r);
  }
  if (h > content.h - 2 * inset) {
    h = content.h - 2 * inset;
    w = rnd(h * r);
  }
  if (w < kCameraMinPx || h < kCameraMinPx) return RectI{};
  bool left = c == CameraCorner::TopLeft || c == CameraCorner::BottomLeft;
  bool top = c == CameraCorner::TopLeft || c == CameraCorner::TopRight;
  int l = left ? inset : content.w - inset - w;
  int t = top ? inset : content.h - inset - h;
  return RectI{l, t, l + w, t + h};
}

CameraState camera_state(int32_t hr) {
  if (hr == S_OK) return CameraState::Running;
  if (hr == S_FALSE) return CameraState::Opening;
  if (hr == E_ACCESSDENIED) return CameraState::Blocked;
  if (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
      hr == MF_E_NO_CAPTURE_DEVICES_AVAILABLE)
    return CameraState::NoDevice;
  if (hr == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED || hr == MF_E_HW_MFT_FAILED_START_STREAMING ||
      hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION))
    return CameraState::InUse;
  return CameraState::Failed;
}

std::wstring_view camera_message(CameraState s) {
  switch (s) {
    case CameraState::NoDevice: return L"NO CAMERA FOUND";
    case CameraState::Blocked: return L"BLOCKED: WINDOWS PRIVACY";
    case CameraState::InUse: return L"CAMERA IN USE BY ANOTHER APP";
    case CameraState::Failed: return L"CAMERA FAILED";
    default: return L"";
  }
}

bool camera_stale(uint64_t last_frame_ms, uint64_t now_ms) {
  return now_ms >= last_frame_ms && now_ms - last_frame_ms >= kCameraStaleMs;
}

uint64_t camera_retry_delay_ms(int failures) {
  if (failures <= 1) return 10000;
  return failures == 2 ? 30000 : 60000;
}

bool camera_may_reopen(int reopens) { return reopens < kCameraMaxReopens; }

bool camera_rows_fit(int64_t scan0, int64_t pitch, int top, int bottom, int64_t l_byte, int64_t r_byte, int64_t len) {
  if (top < 0 || bottom <= top || l_byte < 0 || r_byte <= l_byte || len <= 0) return false;
  // Linear in y: the lowest and highest addresses read are at the first and last row (swapped when bottom-up).
  const int64_t y_lo = pitch >= 0 ? top : bottom - 1, y_hi = pitch >= 0 ? bottom - 1 : top;
  return scan0 + pitch * y_lo + l_byte >= 0 && scan0 + pitch * y_hi + r_byte <= len;
}

std::wstring_view camera_aspect_label(CameraAspect a) { return camera_aspect_key(a); }

std::wstring_view camera_size_label(CameraSize s) {
  switch (s) {
    case CameraSize::Small: return L"SMALL";
    case CameraSize::Large: return L"LARGE";
    default: return L"MEDIUM";
  }
}

std::wstring_view camera_corner_label(CameraCorner c) {
  switch (c) {
    case CameraCorner::TopLeft: return L"TOP LEFT";
    case CameraCorner::TopRight: return L"TOP RIGHT";
    case CameraCorner::BottomLeft: return L"BOTTOM LEFT";
    default: return L"BOTTOM RIGHT";
  }
}

std::wstring camera_res_label(int w, int h) { return std::to_wstring(w) + L" x " + std::to_wstring(h); }

std::wstring camera_test_line(int w, int h, double fps) {
  return camera_res_label(w, h) + L"  " + std::to_wstring(rnd(fps)) + L" FPS";
}

}  // namespace javil
