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
