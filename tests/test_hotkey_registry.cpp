#include <map>
#include <utility>
#include <vector>

#include "check.h"
#include "core/hotkey_registry.h"

using namespace javil;

namespace {

// Behaves like RegisterHotKey: a combination held under any id (or by another app) cannot be taken again.
struct FakeRegistry {
  std::map<std::pair<UINT, UINT>, int> owner;  // (mods, vk) -> action index; -1 = another app
  std::vector<std::pair<char, HotkeyAction>> calls;  // 'r' register, 'u' unregister, in order
  HotkeyOps ops() {
    return {[this](HotkeyAction a, Hotkey h) {
              calls.push_back({'r', a});
              auto key = std::make_pair(h.mods, h.vk);
              if (owner.count(key)) return false;
              owner[key] = static_cast<int>(a);
              return true;
            },
            [this](HotkeyAction a) {
              calls.push_back({'u', a});
              for (auto it = owner.begin(); it != owner.end();) {
                it = it->second == static_cast<int>(a) ? owner.erase(it) : std::next(it);
              }
            }};
  }
};

constexpr UINT AS = MOD_ALT | MOD_SHIFT;
const Hotkey R{AS, 'R'}, D{AS, 'D'}, W{AS, 'W'}, F{AS, 'F'}, S{AS, 'S'}, X{AS, 'X'};

HeldHotkeys keys(Hotkey region, Hotkey desktop, Hotkey window, Hotkey full, Hotkey stop, Hotkey shot = {},
                 Hotkey gif = {}, Hotkey draw = {}, Hotkey replay = {}, Hotkey mark = {}) {
  return {region, desktop, window, full, shot, gif, replay, stop, draw, mark};
}

}  // namespace

TEST(hotkey_rebind_initial_skips_stop) {
  FakeRegistry reg;
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S), false, true, reg.ops());
  CHECK(held == keys(R, D, W, F, {}));
  CHECK_EQ(reg.owner.size(), (size_t)4);
}
TEST(hotkey_rebind_swap_keeps_both) {
  FakeRegistry reg;
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S), false, true, reg.ops());
  held = rebind_hotkeys(held, keys(W, D, R, F, S), false, true, reg.ops());  // Region and Window swap keys
  CHECK(held == keys(W, D, R, F, {}));
}
TEST(hotkey_rebind_moved_key_is_kept) {
  FakeRegistry reg;
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S), false, true, reg.ops());
  held = rebind_hotkeys(held, keys(W, D, X, F, S), false, true, reg.ops());  // Region takes Window's old key
  CHECK(held == keys(W, D, X, F, {}));
}
TEST(hotkey_rebind_old_stop_key_while_recording) {
  FakeRegistry reg;
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S), true, true, reg.ops());
  CHECK(held == keys(R, D, W, F, S));
  held = rebind_hotkeys(held, keys(S, D, W, F, X), true, true, reg.ops());  // Region takes the old Stop key
  CHECK(held == keys(S, D, W, F, X));
  held = rebind_hotkeys(held, keys(S, D, W, F, X), false, true, reg.ops());  // recorder gone: Stop released
  CHECK(held == keys(S, D, W, F, {}));
  CHECK_EQ(reg.owner.size(), (size_t)4);
}
TEST(hotkey_rebind_other_app_key_left_empty) {
  FakeRegistry reg;
  reg.owner[{W.mods, W.vk}] = -1;
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S), false, true, reg.ops());
  CHECK(held == keys(R, D, {}, F, {}));
}
TEST(hotkey_try_replies) {
  HeldHotkeys held = keys(R, D, W, F, {});
  auto free = [](Hotkey) { return true; };
  auto taken = [](Hotkey) { return false; };
  auto msg = [](HotkeyAction a, Hotkey h) { return TryHotkeyMsg{static_cast<uint32_t>(a), h.mods, h.vk}; };
  CHECK_EQ(try_hotkey_reply(held, msg(HotkeyAction::Region, R), taken), kTryHotkeyOk);  // javil's own
  CHECK_EQ(try_hotkey_reply(held, msg(HotkeyAction::Window, R), taken), kTryHotkeyOk);  // own, other action
  CHECK_EQ(try_hotkey_reply(held, msg(HotkeyAction::Stop, X), free), kTryHotkeyOk);
  CHECK_EQ(try_hotkey_reply(held, msg(HotkeyAction::Stop, X), taken), kTryHotkeyInUse);
  CHECK_EQ(try_hotkey_reply(held, msg(HotkeyAction::Region, Hotkey{MOD_ALT, VK_F4}), free), kTryHotkeyNotAllowed);
  CHECK_EQ(try_hotkey_reply(held, msg(HotkeyAction::Region, Hotkey{0, VK_ESCAPE}), free), kTryHotkeyOk);
  CHECK_EQ(try_hotkey_reply(held, TryHotkeyMsg{10, AS, 'X'}, free), kTryHotkeyNotAllowed);
  CHECK_EQ(try_hotkey_reply(held, TryHotkeyMsg{0, 0x8000, 'X'}, free), kTryHotkeyNotAllowed);
}
static_assert(kTryHotkeyOk != 0 && kTryHotkeyInUse != 0 && kTryHotkeyNotAllowed != 0, "0 must never mean success");
TEST(hotkey_held_reply) {  // WM_JAVIL_QUERY_HELD: the capture actions held, with bit 31 marking a real reply
  CHECK_EQ(held_reply(keys(R, D, W, F, S)), LRESULT(0x8000000F));  // Stop is not a capture action
  CHECK_EQ(held_reply(keys(R, D, {}, F, {})), LRESULT(0x8000000B));
  CHECK_EQ(held_reply({}), LRESULT(0x80000000));  // holds nothing: still a valid reply
}

TEST(hotkey_screenshot_is_always_bound) {
  FakeRegistry reg;
  const Hotkey P{0, VK_SNAPSHOT};
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S, P), false, true, reg.ops());
  CHECK(held == keys(R, D, W, F, {}, P));  // like the capture keys, unlike Stop
  CHECK_EQ(held_reply(held), LRESULT(0x8000001F));
}

TEST(hotkey_gif_is_always_bound) {
  FakeRegistry reg;
  const Hotkey P{0, VK_SNAPSHOT}, G{MOD_ALT | MOD_SHIFT, 'G'};
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S, P, G), false, true, reg.ops());
  CHECK(held == keys(R, D, W, F, {}, P, G));
  CHECK_EQ(held_reply(held), LRESULT(0x8000003F));
}

TEST(hotkey_rebind_draw_follows_recording_keys) {
  const Hotkey P{AS, 'P'};
  FakeRegistry a;
  HeldHotkeys idle = rebind_hotkeys({}, keys(R, D, W, F, S, {}, {}, P), false, true, a.ops());
  CHECK(idle == keys(R, D, W, F, {}));  // neither Stop nor Draw
  FakeRegistry b;
  HeldHotkeys rec = rebind_hotkeys({}, keys(R, D, W, F, S, {}, {}, P), true, true, b.ops());
  CHECK(rec == keys(R, D, W, F, S, {}, {}, P));
  FakeRegistry c;
  HeldHotkeys nodraw = rebind_hotkeys({}, keys(R, D, W, F, S), true, true, c.ops());  // Draw unbound
  CHECK(nodraw == keys(R, D, W, F, S));
  CHECK_EQ(held_reply(rec), LRESULT(0x8000000F));  // Draw is not a capture action either
}

TEST(hotkey_recording_start_touches_only_stop_and_draw) {
  const Hotkey P{AS, 'P'};
  FakeRegistry reg;
  const HeldHotkeys wanted = keys(R, D, W, F, S, {}, {}, P);
  HeldHotkeys held = rebind_hotkeys({}, wanted, false, true, reg.ops());
  reg.calls.clear();
  held = bind_recording_hotkeys(held, wanted, true, true, reg.ops());
  CHECK(held == keys(R, D, W, F, S, {}, {}, P));
  CHECK((reg.calls == std::vector<std::pair<char, HotkeyAction>>{{'r', HotkeyAction::Stop}, {'r', HotkeyAction::Draw}}));
  reg.calls.clear();
  held = bind_recording_hotkeys(held, wanted, false, true, reg.ops());  // the recording ends
  CHECK(held == keys(R, D, W, F, {}));
  CHECK((reg.calls ==
         std::vector<std::pair<char, HotkeyAction>>{{'u', HotkeyAction::Stop}, {'u', HotkeyAction::Draw}}));
  CHECK_EQ(reg.owner.size(), (size_t)4);  // the capture keys stayed registered throughout
  reg.calls.clear();
  held = bind_recording_hotkeys(held, keys(R, D, W, F, S), true, true, reg.ops());  // no DRAW key this time
  CHECK(held == keys(R, D, W, F, S));
  CHECK((reg.calls == std::vector<std::pair<char, HotkeyAction>>{{'r', HotkeyAction::Stop}}));
}

TEST(hotkey_draw_key_is_the_recordings) {
  const Hotkey P{AS, 'P'}, Q{AS, 'Q'};
  const HeldHotkeys settings = keys(R, D, W, F, S, {}, {}, Q);  // Settings changed DRAW to Q mid-recording
  CHECK(wanted_hotkeys(settings, P) == keys(R, D, W, F, S, {}, {}, P));  // the recording keeps the key it took
  CHECK(wanted_hotkeys(settings, {}) == keys(R, D, W, F, S));  // no recording, or one with drawing off: no Draw
  // A reload that gives a capture action the recording's DRAW key: the capture key takes it, and the DRAW key is
  // gone for the rest of that recording ([ DRAW ] on the bar still works).
  FakeRegistry reg;
  const HeldHotkeys held = rebind_hotkeys({}, wanted_hotkeys(keys(P, D, W, F, S, {}, {}, Q), P), true, true, reg.ops());
  CHECK(held == keys(P, D, W, F, S));
}

TEST(hotkey_registry_save_replay_only_when_on) {
  const Hotkey V{AS, VK_F10};
  FakeRegistry off;
  HeldHotkeys held = rebind_hotkeys({}, keys(R, D, W, F, S, {}, {}, {}, V), false, false, off.ops());
  CHECK(held == keys(R, D, W, F, {}));  // feature off: the key stays with other apps
  CHECK(held[size_t(HotkeyAction::SaveReplay)].empty());
  CHECK_EQ(held_reply(held), LRESULT(0x8000000F));
  FakeRegistry on;
  held = rebind_hotkeys({}, keys(R, D, W, F, S, {}, {}, {}, V), false, true, on.ops());
  CHECK(held == keys(R, D, W, F, {}, {}, {}, {}, V));  // like the capture keys, unlike Stop
  CHECK_EQ(held_reply(held), LRESULT(0x8000004F));     // bit 6
  CHECK(held[size_t(HotkeyAction::SaveReplay)] == V);
  // Turning the feature off on a reload releases the key.
  held = rebind_hotkeys(held, keys(R, D, W, F, S, {}, {}, {}, V), false, false, on.ops());
  CHECK(held[size_t(HotkeyAction::SaveReplay)].empty());
}

TEST(hotkey_held_reply_has_mark) {  // bit 9, held or not as Settings asks
  CHECK_EQ(held_reply(keys(R, D, W, F, S, {}, {}, {}, {}, {AS, 'M'})), LRESULT(0x8000020F));
}

TEST(hotkey_mark_is_held_for_a_recording_or_replay) {
  const Hotkey M{AS, 'M'};
  const HeldHotkeys wanted = keys(R, D, W, F, S, {}, {}, {}, {}, M);
  const auto marks = [](const HeldHotkeys& h) { return !h[size_t(HotkeyAction::Mark)].empty(); };
  FakeRegistry reg;
  HeldHotkeys held = rebind_hotkeys({}, wanted, false, false, reg.ops());
  CHECK(!marks(held));  // neither
  held = bind_recording_hotkeys(held, wanted, true, false, reg.ops());
  CHECK(marks(held));
  held = bind_recording_hotkeys(held, wanted, false, false, reg.ops());
  CHECK(!marks(held));  // the recording was all that needed it
  held = rebind_hotkeys(held, wanted, false, true, reg.ops());
  CHECK(marks(held));  // instant replay is on
  reg.calls.clear();
  held = bind_recording_hotkeys(held, wanted, true, true, reg.ops());
  held = bind_recording_hotkeys(held, wanted, false, true, reg.ops());
  CHECK(marks(held));
  for (const auto& c : reg.calls) CHECK(c.second != HotkeyAction::Mark);  // never let go meanwhile
  held = rebind_hotkeys(held, wanted, true, false, reg.ops());  // settings read again during a recording
  CHECK(marks(held));
}
