#include "check.h"
#include "core/client_crop.h"

using namespace javil;

TEST(client_crop_captioned_window) {
  // Frame 1000x700 at (100,50); caption 31 px tall, 1 px side and bottom border.
  const RectI frame{100, 50, 1100, 750};
  const RectI client{101, 81, 1099, 749};
  CHECK(client_crop(frame, client, {1000, 700}) == (RectI{1, 31, 999, 699}));
}

TEST(client_crop_borderless_is_whole_frame) {
  const RectI frame{0, 0, 1920, 1080};
  CHECK(client_crop(frame, frame, {1920, 1080}) == (RectI{0, 0, 1920, 1080}));
}

TEST(client_crop_clamped_to_content) {
  // The frame is a little smaller than the window just now (mid-resize): the box stops at the content.
  CHECK(client_crop({0, 0, 800, 600}, {8, 31, 808, 600}, {790, 590}) == (RectI{8, 31, 790, 590}));
  // Client reaching out of the frame on the left and top.
  CHECK(client_crop({100, 100, 900, 700}, {50, 60, 900, 700}, {800, 600}) == (RectI{0, 0, 800, 600}));
}

TEST(client_crop_empty_client_is_whole_frame) {
  CHECK(client_crop({10, 10, 810, 610}, {0, 0, 0, 0}, {800, 600}) == (RectI{0, 0, 800, 600}));
  CHECK(client_crop({10, 10, 810, 610}, {20, 20, 20, 50}, {800, 600}) == (RectI{0, 0, 800, 600}));
}

TEST(client_crop_client_outside_frame_is_whole_frame) {
  CHECK(client_crop({0, 0, 800, 600}, {2000, 2000, 2100, 2100}, {800, 600}) == (RectI{0, 0, 800, 600}));
}

TEST(client_crop_odd_sizes) {
  CHECK(client_crop({5, 5, 806, 606}, {6, 36, 805, 605}, {801, 601}) == (RectI{1, 31, 800, 600}));
}

TEST(client_crop_no_content) {
  CHECK(client_crop({0, 0, 800, 600}, {1, 31, 799, 599}, {0, 0}) == (RectI{0, 0, 0, 0}));
}

TEST(captured_rect_on_screen) {
  // The crop box, back on the screen: the frame's top-left plus the box.
  const RectI frame{100, 50, 1100, 750};
  const RectI crop = client_crop(frame, {101, 81, 1099, 749}, {1000, 700});
  CHECK(client_screen_rect(frame, crop) == (RectI{101, 81, 1099, 749}));
}
