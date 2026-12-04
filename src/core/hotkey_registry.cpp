#include "core/hotkey_registry.h"

namespace javil {

HeldHotkeys rebind_hotkeys(const HeldHotkeys& held, const HeldHotkeys& wanted, bool with_recording_keys, const HotkeyOps& ops) {
  for (int i = 0; i < kHotkeyActionCount; ++i) {
    if (!held[i].empty()) ops.unreg(static_cast<HotkeyAction>(i));
  }
  HeldHotkeys now{};
  for (int i = 0; i < kHotkeyActionCount; ++i) {
    auto a = static_cast<HotkeyAction>(i);
    if ((a == HotkeyAction::Stop || a == HotkeyAction::Draw) && !with_recording_keys) continue;
    if (!wanted[i].empty() && ops.reg(a, wanted[i])) now[i] = wanted[i];
  }
  return now;
}

LRESULT held_reply(const HeldHotkeys& held) {
  LRESULT r = kQueryHeldValid;
  for (int i = 0; i < static_cast<int>(HotkeyAction::Stop); ++i)
    if (!held[size_t(i)].empty()) r |= LRESULT(1) << i;
  return r;
}

LRESULT try_hotkey_reply(const HeldHotkeys& held, const TryHotkeyMsg& m,
                         const std::function<bool(Hotkey)>& try_register) {
  constexpr uint32_t kMods = MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;
  Hotkey h{m.mods, m.vk};
  if (m.action >= static_cast<uint32_t>(kHotkeyActionCount) || (m.mods & ~kMods) || !hotkey_is_allowed(h)) {
    return kTryHotkeyNotAllowed;
  }
  for (const Hotkey& mine : held) {
    if (mine == h) return kTryHotkeyOk;
  }
  return try_register(h) ? kTryHotkeyOk : kTryHotkeyInUse;
}

}  // namespace javil
