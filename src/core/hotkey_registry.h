#pragma once
#include <array>
#include <functional>

#include "core/hotkey.h"
#include "core/ipc.h"

namespace javil {

// The combination the tray holds under each action's hotkey id; empty means none.
using HeldHotkeys = std::array<Hotkey, kHotkeyActionCount>;

// Wraps RegisterHotKey / UnregisterHotKey for one action's id, so the binding order can be tested.
struct HotkeyOps {
  std::function<bool(HotkeyAction, Hotkey)> reg;
  std::function<void(HotkeyAction)> unreg;
};

// Releases every id in `held` first, then registers `wanted` (Stop and Draw only if `with_recording_keys`, SaveReplay only if
// `with_replay_key`, i.e. while instant replay is on, Mark for either), so a combination that
// moves between actions, or two actions that swap keys, never collide with the old binding. Returns what is held.
HeldHotkeys rebind_hotkeys(const HeldHotkeys& held, const HeldHotkeys& wanted, bool with_recording_keys,
                          bool with_replay_key, const HotkeyOps& ops);

// A recording starts (`on`) or ends: releases what is held under Stop and Draw, then, on, registers wanted's Stop and
// Draw. Mark comes and goes with them unless instant replay, which needs it too, is on (`with_replay_key`). The capture
// keys are never released, so no other app can take one meanwhile. Returns what is held.
HeldHotkeys bind_recording_hotkeys(const HeldHotkeys& held, const HeldHotkeys& wanted, bool on, bool with_replay_key,
                                   const HotkeyOps& ops);

// What the tray wants held: the settings' keys, but Draw is `draw`, the DRAW key the running recording started with
// (empty while none runs, or when it started with drawing off). A change in Settings applies from the next recording.
HeldHotkeys wanted_hotkeys(const HeldHotkeys& settings, Hotkey draw);

// Answer to WM_JAVIL_QUERY_HELD: kQueryHeldValid plus bit i for each capture action i held (Stop is never listed).
LRESULT held_reply(const HeldHotkeys& held);

// Answer to a kCopyTryHotkey request. A combination the tray already holds is OK (it is javil's own);
// `try_register` registers and releases a scratch id and says whether that worked.
LRESULT try_hotkey_reply(const HeldHotkeys& held, const TryHotkeyMsg& m,
                         const std::function<bool(Hotkey)>& try_register);

}  // namespace javil
