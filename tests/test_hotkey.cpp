#include <array>

#include "check.h"
#include "core/hotkey.h"

using namespace javil;

TEST(hotkey_strings) {
  Hotkey h{MOD_ALT | MOD_SHIFT, 'R'};
  CHECK(hotkey_to_string(h) == L"ALT+SHIFT+R");
  CHECK(hotkey_from_string(L"alt+shift+r") == h);
  CHECK(hotkey_to_string(Hotkey{MOD_CONTROL | MOD_WIN, VK_F5}) == L"CTRL+WIN+F5");
  CHECK(hotkey_to_string(Hotkey{}) == L"NONE");
  CHECK(hotkey_from_string(L"NONE") == Hotkey{});
  CHECK(!hotkey_from_string(L"ALT+BANANA"));
}

TEST(hotkey_key_names) {
  CHECK(hotkey_from_string(L"PRTSC") == (Hotkey{0, VK_SNAPSHOT}));
  CHECK(hotkey_from_string(L"ctrl+num7") == (Hotkey{MOD_CONTROL, VK_NUMPAD7}));
  CHECK(hotkey_from_string(L"ALT+PGUP") == (Hotkey{MOD_ALT, VK_PRIOR}));
  CHECK(hotkey_from_string(L"ALT+PGDN") == (Hotkey{MOD_ALT, VK_NEXT}));
  CHECK(hotkey_from_string(L"ALT+F24") == (Hotkey{MOD_ALT, VK_F24}));
  CHECK(hotkey_to_string(Hotkey{MOD_ALT, 0xBA}) == L"ALT+;");
  CHECK(hotkey_to_string(Hotkey{MOD_ALT, 0xE2}) == L"ALT+VK_E2");
  CHECK(!hotkey_from_string(L""));
  CHECK(!hotkey_from_string(L"ALT+"));
  CHECK(!hotkey_from_string(L"ALT+SHIFT"));
  CHECK(!hotkey_from_string(L"R+ALT"));
  // Round trip a sample of named keys with all modifiers.
  for (UINT vk : {(UINT)'A', (UINT)'0', (UINT)VK_F1, (UINT)VK_SPACE, (UINT)VK_PAUSE, (UINT)VK_LEFT, (UINT)VK_NUMPAD0}) {
    Hotkey h{MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN, vk};
    CHECK(hotkey_from_string(hotkey_to_string(h)) == h);
  }
}

TEST(hotkey_punctuation_keys) {  // Ctrl+/ and the other non-letter keys survive the settings file
  CHECK(hotkey_to_string(Hotkey{MOD_CONTROL, VK_OEM_2}) == L"CTRL+/");
  CHECK(hotkey_from_string(L"ctrl+/") == (Hotkey{MOD_CONTROL, VK_OEM_2}));
  CHECK(hotkey_from_string(L"CTRL+=") == (Hotkey{MOD_CONTROL, VK_OEM_PLUS}));
  CHECK(hotkey_from_string(L"ALT+NUMPLUS") == (Hotkey{MOD_ALT, VK_ADD}));
  CHECK(hotkey_display(Hotkey{MOD_CONTROL, VK_OEM_2}) == L"Ctrl+/");
  CHECK(hotkey_display(Hotkey{MOD_CONTROL, VK_RETURN}) == L"Ctrl+Enter");
  for (UINT vk : {VK_OEM_1, VK_OEM_2, VK_OEM_3, VK_OEM_4, VK_OEM_5, VK_OEM_6, VK_OEM_7, VK_OEM_PLUS, VK_OEM_MINUS,
                  VK_OEM_COMMA, VK_OEM_PERIOD, VK_MULTIPLY, VK_ADD, VK_SUBTRACT, VK_DECIMAL, VK_DIVIDE, VK_TAB,
                  VK_RETURN, VK_CAPITAL, VK_SCROLL, VK_NUMLOCK, VK_APPS}) {
    const Hotkey h{MOD_CONTROL | MOD_SHIFT, vk};
    CHECK(hotkey_to_string(h).find(L"VK_") == std::wstring::npos);
    CHECK(hotkey_from_string(hotkey_to_string(h)) == h);
  }
  // Keys with no name (another layout's extra key, media keys) still round trip as VK_ hex.
  for (UINT vk : {0xE2u, (UINT)VK_VOLUME_UP, 0xBAu}) {
    const Hotkey h{MOD_ALT, vk};
    CHECK(hotkey_from_string(hotkey_to_string(h)) == h);
  }
  CHECK(hotkey_from_string(L"ALT+VK_E2") == (Hotkey{MOD_ALT, 0xE2}));
  CHECK(!hotkey_from_string(L"ALT+VK_"));
  CHECK(!hotkey_from_string(L"ALT+VK_0"));
  CHECK(!hotkey_from_string(L"ALT+VK_100"));
  CHECK(!hotkey_from_string(L"ALT+VK_ZZ"));
}

TEST(hotkey_allowed) {
  CHECK(hotkey_is_allowed({MOD_ALT, 'R'}));
  CHECK(hotkey_is_allowed({0, 'R'}));                // a single key is fine
  CHECK(hotkey_is_allowed({0, VK_F9}));
  CHECK(hotkey_is_allowed({0, VK_F4}));              // only Alt+F4 is reserved
  CHECK(hotkey_is_allowed({0, VK_ESCAPE}));
  CHECK(hotkey_is_allowed({0, VK_SNAPSHOT}));        // PrintScreen alone is fine
  CHECK(!hotkey_is_allowed({MOD_SHIFT, VK_SHIFT}));  // modifier-only
  CHECK(hotkey_is_allowed({MOD_ALT, VK_ESCAPE}));
  CHECK(!hotkey_is_allowed({MOD_ALT, 0}));
  CHECK(!hotkey_is_allowed({MOD_ALT, VK_F4}));                   // Alt+F4 closes windows; never a hotkey
  CHECK(hotkey_is_allowed({MOD_ALT | MOD_SHIFT, VK_F4}));        // only exactly Alt+F4 is reserved
  CHECK(hotkey_is_allowed({MOD_CONTROL, VK_F4}));
}

TEST(hotkey_conflict) {
  std::array<Hotkey, kHotkeyActionCount> k{{{MOD_ALT | MOD_SHIFT, 'R'},
                                            {MOD_ALT | MOD_SHIFT, 'D'},
                                            {MOD_ALT | MOD_SHIFT, 'W'},
                                            {MOD_ALT | MOD_SHIFT, 'F'},
                                            {0, VK_SNAPSHOT},
                                            {MOD_ALT | MOD_SHIFT, 'G'},
                                            {MOD_ALT | MOD_SHIFT, VK_F10},
                                            {MOD_ALT | MOD_SHIFT, 'S'},
                                            {MOD_ALT | MOD_SHIFT, 'P'}}};
  CHECK(find_conflict(k, HotkeyAction::Region, {MOD_ALT | MOD_SHIFT, 'P'}) == HotkeyAction::Draw);
  CHECK(find_conflict(k, HotkeyAction::Region, {MOD_ALT | MOD_SHIFT, 'W'}) == HotkeyAction::Window);
  CHECK(find_conflict(k, HotkeyAction::Region, {0, VK_SNAPSHOT}) == HotkeyAction::Screenshot);
  CHECK(find_conflict(k, HotkeyAction::Region, {MOD_ALT | MOD_SHIFT, 'G'}) == HotkeyAction::Gif);
  CHECK(action_label(HotkeyAction::Gif) == L"RECORD GIF");
  CHECK(!find_conflict(k, HotkeyAction::Region, {MOD_ALT | MOD_SHIFT, 'R'}));
  CHECK(!find_conflict(k, HotkeyAction::Region, Hotkey{}));
}

TEST(hotkey_labels) {
  CHECK(action_label(HotkeyAction::Region) == L"RECORD REGION");
  CHECK(action_label(HotkeyAction::DesktopRegion) == L"RECORD DESKTOP REGION");
  CHECK(action_label(HotkeyAction::Window) == L"RECORD WINDOW");
  CHECK(action_label(HotkeyAction::FullScreen) == L"RECORD FULL SCREEN");
  CHECK(action_label(HotkeyAction::Stop) == L"STOP RECORDING");
  CHECK(action_label(HotkeyAction::Draw) == L"DRAW ON SCREEN");
}

TEST(modifier_keys) {
  for (UINT vk : {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU,
                  VK_LWIN, VK_RWIN})
    CHECK(is_modifier_vk(vk));
  CHECK(!is_modifier_vk('W'));
  CHECK(!is_modifier_vk(VK_SNAPSHOT));
}
TEST(hotkey_display_names) {  // the mixed-case form used in notifications
  CHECK(hotkey_display(Hotkey{MOD_ALT | MOD_SHIFT, 'R'}) == L"Alt+Shift+R");
  CHECK(hotkey_display(Hotkey{MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN, VK_F12}) == L"Ctrl+Alt+Shift+Win+F12");
  CHECK(hotkey_display(Hotkey{0, VK_SNAPSHOT}) == L"PrintScreen");
  CHECK(hotkey_display(Hotkey{MOD_CONTROL, VK_SPACE}) == L"Ctrl+Space");
  CHECK(hotkey_display(Hotkey{MOD_CONTROL, VK_NEXT}) == L"Ctrl+PgDn");
  CHECK(hotkey_display(Hotkey{MOD_CONTROL, VK_NUMPAD5}) == L"Ctrl+Num5");
  CHECK(hotkey_display(Hotkey{}) == L"None");
}

TEST(hotkey_save_replay_label) { CHECK(action_label(HotkeyAction::SaveReplay) == L"SAVE REPLAY"); }
TEST(hotkey_count_is_ten) {
  CHECK_EQ(kHotkeyActionCount, 10);
  CHECK(action_label(HotkeyAction::Mark) == L"MARK A MOMENT");
  CHECK((int)HotkeyAction::Mark > (int)HotkeyAction::Stop);  // bound only while something can be marked
  CHECK((int)HotkeyAction::SaveReplay < (int)HotkeyAction::Stop);  // always bound, like the capture keys
}

namespace {
std::array<Hotkey, kHotkeyActionCount> sample_keys() {
  std::array<Hotkey, kHotkeyActionCount> k{};
  k[size_t(HotkeyAction::Region)] = {0, VK_OEM_2};
  k[size_t(HotkeyAction::FullScreen)] = {0, VK_OEM_5};
  k[size_t(HotkeyAction::SaveReplay)] = {0, VK_NEXT};
  return k;
}
constexpr uint32_t bit(HotkeyAction a) { return 1u << static_cast<int>(a); }
}  // namespace

TEST(taken_keys_warning_names_one_key) {
  const auto w = taken_keys_warning(bit(HotkeyAction::SaveReplay), 0, sample_keys());
  CHECK(w.has_value());
  CHECK(w->title == L"KEY IN USE BY ANOTHER PROGRAM");
  CHECK(w->body.find(hotkey_display(sample_keys()[size_t(HotkeyAction::SaveReplay)]) + L" (save replay)") == 0);
  CHECK(w->body.find(L"Settings") != std::wstring::npos);
  CHECK(w->log.find(L"SAVE REPLAY = " + hotkey_to_string(sample_keys()[size_t(HotkeyAction::SaveReplay)])) !=
        std::wstring::npos);
  CHECK(w->body.size() <= 255);
}

TEST(taken_keys_warning_names_several) {
  const uint32_t taken = bit(HotkeyAction::Region) | bit(HotkeyAction::FullScreen) | bit(HotkeyAction::SaveReplay);
  const auto w = taken_keys_warning(taken, 0, sample_keys());
  CHECK(w.has_value());
  CHECK(w->title == L"KEYS IN USE BY ANOTHER PROGRAM");
  CHECK(w->body.find(L"(record region)") != std::wstring::npos);
  CHECK(w->body.find(L"(save replay)") != std::wstring::npos);
  CHECK(w->body.size() <= 255);
}

TEST(taken_keys_warning_only_for_new_keys) {
  const uint32_t replay = bit(HotkeyAction::SaveReplay), region = bit(HotkeyAction::Region);
  CHECK(!taken_keys_warning(0, 0, sample_keys()));
  CHECK(!taken_keys_warning(replay, replay, sample_keys()));           // already said
  CHECK(!taken_keys_warning(replay, replay | region, sample_keys()));  // fewer than before
  const auto w = taken_keys_warning(replay | region, replay, sample_keys());
  CHECK(w.has_value());
  CHECK(w->body.find(L"(record region)") != std::wstring::npos);  // the whole set, the new one included
}
