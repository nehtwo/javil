#include "check.h"
#include "core/widgets_logic.h"

using namespace javil;

TEST(radio_wraps) {
  CHECK_EQ(radio_move(0, 4, -1), 3);
  CHECK_EQ(radio_move(3, 4, 1), 0);
  CHECK_EQ(radio_move(1, 4, 1), 2);
}

TEST(slider_snaps) {
  CHECK_EQ(slider_value_from_x(100, 100, 200), 0);
  CHECK_EQ(slider_value_from_x(156, 100, 200), 60);
  CHECK_EQ(slider_value_from_x(999, 100, 200), 100);
  CHECK_EQ(slider_value_from_x(0, 100, 200), 0);
}

TEST(slider_with_range_and_step) {
  // 5..100 in steps of 5 over a 190 px track.
  CHECK_EQ(slider_value_from_x(100, 100, 290, 5, 100, 5), 5);
  CHECK_EQ(slider_value_from_x(290, 100, 290, 5, 100, 5), 100);
  CHECK_EQ(slider_value_from_x(195, 100, 290, 5, 100, 5), 55);  // half way: 52.5 snaps to 55
  CHECK_EQ(slider_value_from_x(-50, 100, 290, 5, 100, 5), 5);
  CHECK_EQ(slider_value_from_x(9999, 100, 290, 5, 100, 5), 100);
  CHECK_EQ(slider_value_from_x(100, 100, 100, 5, 100, 5), 5);  // empty track
  CHECK_EQ(slider_value_from_x(120, 100, 290, 5, 100, 5), 15);  // 10.5% of 95 = 10 above min
  // the three-argument form is still the 0..100 volume slider in tens
  CHECK_EQ(slider_value_from_x(156, 100, 200), 60);
}

TEST(slider_keyboard_step) {
  CHECK_EQ(slider_step(15, 1, 5, 100, 5), 20);
  CHECK_EQ(slider_step(15, -1, 5, 100, 5), 10);
  CHECK_EQ(slider_step(5, -1, 5, 100, 5), 5);
  CHECK_EQ(slider_step(100, 1, 5, 100, 5), 100);
  CHECK_EQ(slider_step(60, 1, 0, 100, 10), 70);
  CHECK_EQ(slider_step(0, -1, 0, 100, 10), 0);
}

TEST(keybox_flow) {
  KeyBoxState s;
  s.phase = KeyBoxState::Listening;
  CHECK(on_key(s, VK_SHIFT, MOD_SHIFT).kind == KeyBoxOutcome::None);
  auto o = on_key(s, 'Q', MOD_CONTROL | MOD_SHIFT);
  CHECK(o.kind == KeyBoxOutcome::Propose && o.hotkey == Hotkey{MOD_CONTROL | MOD_SHIFT, 'Q'});
  s.phase = KeyBoxState::Listening;
  CHECK(on_key(s, VK_ESCAPE, 0).kind == KeyBoxOutcome::Cancel);
  s.phase = KeyBoxState::Listening;
  CHECK(on_key(s, VK_BACK, 0).kind == KeyBoxOutcome::Clear);
  s.phase = KeyBoxState::Listening;
  CHECK(on_key(s, 'Q', 0).kind == KeyBoxOutcome::Propose);  // a single key is fine
  s.phase = KeyBoxState::Listening;
  CHECK(on_key(s, VK_F4, MOD_ALT).kind == KeyBoxOutcome::None);  // Alt+F4 is not allowed: keep listening
  CHECK(s.phase == KeyBoxState::Listening);
}

TEST(focus_order) {
  CHECK_EQ(focus_next(4, 5, false), 0);
  CHECK_EQ(focus_next(0, 5, true), 4);
}


TEST(caret_blinks_at_1hz) {
  CHECK(caret_visible_at(0, true));
  CHECK(caret_visible_at(499, true));
  CHECK(!caret_visible_at(500, true));
  CHECK(!caret_visible_at(999, true));
  CHECK(caret_visible_at(1000, true));
  CHECK(caret_visible_at(500, false));  // animations off: steady
}

TEST(list_hover_row_takes_the_inversion) {
  CHECK_EQ(list_inverted_row(2, -1), 2);  // no hover: the current choice
  CHECK_EQ(list_inverted_row(2, 0), 0);   // hover wins, so only one row is ever inverted
  CHECK_EQ(list_inverted_row(-1, -1), -1);
}

TEST(list_scroll_keeps_the_row_in_view) {
  // 20 rows, 5 visible
  CHECK_EQ(list_top_for(0, 3, 5, 20), 0);   // already in view
  CHECK_EQ(list_top_for(0, 7, 5, 20), 3);   // below: the row becomes the last visible
  CHECK_EQ(list_top_for(10, 4, 5, 20), 4);  // above: the row becomes the first visible
  CHECK_EQ(list_top_for(0, 99, 5, 20), 15); // past the end is clamped
  CHECK_EQ(list_top_for(7, 2, 30, 20), 0);  // everything fits: no scroll
  CHECK_EQ(list_clamp_top(-3, 5, 20), 0);
  CHECK_EQ(list_clamp_top(40, 5, 20), 15);
  CHECK_EQ(list_clamp_top(2, 0, 20), 0);    // nothing visible
  for (int row = 0; row < 20; ++row) {      // every row can be brought into view
    const int top = list_top_for(0, row, 5, 20);
    CHECK(row >= top && row < top + 5);
  }
}
