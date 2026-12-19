#include "check.h"
#include "core/hotkey_catch.h"

using namespace javil;

TEST(catch_exact_match_fires) {
  KeyCatcher c;
  CHECK(c.empty());
  c.add(3, {MOD_ALT | MOD_SHIFT, 'R'});
  CHECK(!c.empty());
  CHECK_EQ(c.on_key('R', MOD_ALT | MOD_SHIFT, true), 3);
}

TEST(catch_mods_must_match_exactly) {
  KeyCatcher c;
  c.add(3, {MOD_ALT, 'R'});
  CHECK_EQ(c.on_key('R', 0, true), 0);
  CHECK_EQ(c.on_key('R', MOD_ALT | MOD_SHIFT, true), 0);
  CHECK_EQ(c.on_key('R', MOD_CONTROL, true), 0);
  CHECK_EQ(c.on_key('T', MOD_ALT, true), 0);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 3);
}

TEST(catch_single_key_needs_no_mods) {
  KeyCatcher c;
  c.add(5, {0, VK_F9});
  CHECK_EQ(c.on_key(VK_F9, MOD_CONTROL, true), 0);
  CHECK_EQ(c.on_key(VK_F9, 0, true), 5);
}

TEST(catch_repeat_is_suppressed_until_key_up) {
  KeyCatcher c;
  c.add(3, {MOD_ALT, 'R'});
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 3);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 0);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 0);
  CHECK_EQ(c.on_key('R', MOD_ALT, false), 0);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 3);  // a new press fires again
}

TEST(catch_key_up_after_mods_released_still_resets) {
  KeyCatcher c;
  c.add(3, {MOD_ALT, 'R'});
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 3);
  CHECK_EQ(c.on_key('R', 0, false), 0);  // Alt let go first
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 3);
}

TEST(catch_unmatched_down_does_not_arm_repeat) {
  KeyCatcher c;
  c.add(3, {MOD_ALT, 'R'});
  CHECK_EQ(c.on_key('R', 0, true), 0);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 3);  // Alt pressed while R is held fires once
}

TEST(catch_multiple_keys) {
  KeyCatcher c;
  c.add(1, {MOD_ALT, 'R'});
  c.add(2, {0, VK_F9});
  c.add(4, {MOD_CONTROL, 'R'});
  CHECK_EQ(c.on_key(VK_F9, 0, true), 2);
  CHECK_EQ(c.on_key('R', MOD_CONTROL, true), 4);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 0);  // R is still down from the Ctrl press
  c.on_key('R', 0, false);
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 1);
  CHECK_EQ(c.on_key(VK_F9, 0, true), 0);  // still held
}

TEST(catch_remove_and_replace) {
  KeyCatcher c;
  c.add(1, {MOD_ALT, 'R'});
  c.add(1, {MOD_ALT, 'T'});  // same id: replaced
  CHECK_EQ(c.on_key('R', MOD_ALT, true), 0);
  CHECK_EQ(c.on_key('T', MOD_ALT, true), 1);
  c.remove(1);
  CHECK(c.empty());
  c.on_key('T', MOD_ALT, false);
  CHECK_EQ(c.on_key('T', MOD_ALT, true), 0);
  c.remove(9);  // unknown id: nothing
}

TEST(key_catcher_lists_its_ids) {
  KeyCatcher c;
  CHECK(c.id_mask() == 0u);
  c.add(7, {0, VK_NEXT});
  c.add(1, {0, VK_OEM_2});
  CHECK(c.id_mask() == ((1u << 6) | (1u << 0)));  // id N is bit N-1, as the action index
  c.remove(7);
  CHECK(c.id_mask() == 1u);
}
