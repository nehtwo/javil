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

TEST(camera_stale_after_three_seconds) {
  CHECK(!camera_stale(10000, 10000));
  CHECK(!camera_stale(10000, 12999));
  CHECK(camera_stale(10000, 13000));
  CHECK(camera_stale(10000, 60000));
  CHECK(!camera_stale(10000, 9000));  // a clock behind the frame never wraps into stale
  CHECK(!camera_stale(UINT64_MAX, 0));
}

TEST(camera_rows_fit_bounds) {
  // 4 rows of 16 bytes, pitch 16, top-down: the whole buffer is 64 bytes.
  CHECK(camera_rows_fit(0, 16, 0, 4, 0, 16, 64));
  CHECK(!camera_rows_fit(0, 16, 0, 4, 0, 16, 63));  // the last byte of the last row is past the end
  CHECK(!camera_rows_fit(0, 16, 0, 5, 0, 16, 64));  // one row too many
  CHECK(camera_rows_fit(0, 16, 1, 3, 4, 12, 44));   // a sub-rectangle ends at 2 * 16 + 12
  CHECK(!camera_rows_fit(0, 16, 1, 3, 4, 12, 43));
  CHECK(!camera_rows_fit(-1, 16, 0, 4, 0, 16, 64));  // the first byte before the start
  // Bottom-up: row 0 is the last in memory (scan0 48), row 3 the first (offset 0).
  CHECK(camera_rows_fit(48, -16, 0, 4, 0, 16, 64));
  CHECK(!camera_rows_fit(48, -16, 0, 4, 0, 16, 63));  // row 0 ends at 64
  CHECK(!camera_rows_fit(47, -16, 0, 4, 0, 16, 64));  // row 3 starts at -1
  CHECK(!camera_rows_fit(48, -16, 0, 5, 0, 16, 64));  // row 4 would start at -16
  CHECK(camera_rows_fit(48, -16, 1, 3, 4, 12, 64));
  CHECK(!camera_rows_fit(0, 16, 2, 2, 0, 16, 64));   // nothing to read
}

TEST(camera_retry_delay_backs_off_to_a_minute) {
  CHECK_EQ(camera_retry_delay_ms(0), uint64_t(10000));  // before any failure counts as the first
  CHECK_EQ(camera_retry_delay_ms(1), uint64_t(10000));
  CHECK_EQ(camera_retry_delay_ms(2), uint64_t(30000));
  CHECK_EQ(camera_retry_delay_ms(3), uint64_t(60000));
  CHECK_EQ(camera_retry_delay_ms(4), uint64_t(60000));
  CHECK_EQ(camera_retry_delay_ms(1000000), uint64_t(60000));  // capped
  CHECK_EQ(camera_retry_delay_ms(-5), uint64_t(10000));
}

TEST(camera_reopens_are_limited_per_run) {
  CHECK(camera_may_reopen(0));
  CHECK(camera_may_reopen(4));
  CHECK(!camera_may_reopen(5));  // the fifth reopen failed: no sixth
  CHECK(!camera_may_reopen(50));
  CHECK_EQ(kCameraMaxReopens, 5);
}
