#include <windows.h>
#include <mferror.h>
#include <winerror.h>

#include "check.h"
#include "core/camera_logic.h"

using namespace javil;

TEST(camera_rect_corners) {
  CHECK(camera_rect({1920, 1080}, CameraAspect::Wide, CameraSize::Medium, CameraCorner::BottomRight) ==
        (RectI{1465, 810, 1888, 1048}));
  CHECK(camera_rect({1280, 720}, CameraAspect::Square, CameraSize::Small, CameraCorner::TopLeft) ==
        (RectI{22, 22, 130, 130}));
  CHECK(camera_rect({1280, 720}, CameraAspect::Square, CameraSize::Small, CameraCorner::TopRight) ==
        (RectI{1150, 22, 1258, 130}));
  CHECK(camera_rect({1280, 720}, CameraAspect::Square, CameraSize::Small, CameraCorner::BottomLeft) ==
        (RectI{22, 590, 130, 698}));
  RectI std43 = camera_rect({1920, 1080}, CameraAspect::Standard, CameraSize::Medium, CameraCorner::TopLeft);
  CHECK(std43.h() == 238 && std43.w() == 317);  // round(238 * 4 / 3)
}

TEST(camera_rect_small_and_narrow_content) {
  CHECK(camera_rect({300, 1000}, CameraAspect::Wide, CameraSize::Large, CameraCorner::BottomLeft) ==
        (RectI{9, 832, 291, 991}));
  CHECK(camera_rect({40, 40}, CameraAspect::Wide, CameraSize::Small, CameraCorner::TopLeft) == RectI{});
  CHECK(camera_rect({0, 0}, CameraAspect::Wide, CameraSize::Small, CameraCorner::TopLeft) == RectI{});
}

TEST(camera_crop_centres) {
  CHECK(camera_crop({640, 480}, CameraAspect::Wide) == (RectI{0, 60, 640, 420}));
  CHECK(camera_crop({1280, 720}, CameraAspect::Square) == (RectI{280, 0, 1000, 720}));
  CHECK(camera_crop({1280, 720}, CameraAspect::Wide) == (RectI{0, 0, 1280, 720}));
}

TEST(choose_camera_mode_rules) {
  std::vector<CameraMode> m{{640, 480, 30}, {1280, 720, 60}, {1280, 720, 30}, {1920, 1080, 5}, {1920, 1080, 15}};
  CHECK(choose_camera_mode(m, 1280, 720) == 2);
  CHECK(choose_camera_mode(m, 1920, 1080) == 4);
  CHECK(choose_camera_mode(m, 1760, 990) == 4);
  CHECK(choose_camera_mode(m, 1600, 900) == 2);
  CHECK(choose_camera_mode({{1280, 720, 60}}, 1280, 720) == 0);
  CHECK(choose_camera_mode({}, 1280, 720) == -1);
  CHECK(camera_resolutions(m) == (std::vector<Size>{{1920, 1080}, {1280, 720}, {640, 480}}));
}

TEST(camera_labels) {
  CHECK(camera_res_label(1280, 720) == L"1280 x 720");
  CHECK(camera_test_line(1280, 720, 29.97) == L"1280 x 720  30 FPS");
  CHECK(camera_corner_label(CameraCorner::BottomRight) == L"BOTTOM RIGHT");
  CHECK(camera_aspect_label(CameraAspect::Standard) == L"4:3");
  CHECK(camera_size_label(CameraSize::Small) == L"SMALL");
}

TEST(camera_state_from_errors) {
  CHECK(camera_state(S_OK) == CameraState::Running);
  CHECK(camera_state(S_FALSE) == CameraState::Opening);
  CHECK(camera_state(E_ACCESSDENIED) == CameraState::Blocked);
  CHECK(camera_state(HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) == CameraState::NoDevice);
  CHECK(camera_state(HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED)) == CameraState::NoDevice);
  CHECK(camera_state(MF_E_NO_CAPTURE_DEVICES_AVAILABLE) == CameraState::NoDevice);
  CHECK(camera_state(MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED) == CameraState::InUse);
  CHECK(camera_state(MF_E_HW_MFT_FAILED_START_STREAMING) == CameraState::InUse);
  CHECK(camera_state(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)) == CameraState::InUse);
  CHECK(camera_state(E_FAIL) == CameraState::Failed);
}

TEST(camera_messages) {
  CHECK(camera_message(CameraState::NoDevice) == L"NO CAMERA FOUND");
  CHECK(camera_message(CameraState::Blocked) == L"BLOCKED: WINDOWS PRIVACY");
  CHECK(camera_message(CameraState::InUse) == L"CAMERA IN USE BY ANOTHER APP");
  CHECK(camera_message(CameraState::Failed) == L"CAMERA FAILED");
  CHECK(camera_message(CameraState::Off).empty());
  CHECK(camera_message(CameraState::Opening).empty());
  CHECK(camera_message(CameraState::Running).empty());
}
