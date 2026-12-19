#pragma once
#include <windows.h>

#include <cstdint>
#include <vector>

#include "core/hotkey.h"

namespace javil {

// A hotkey another app holds, so RegisterHotKey refused it; the tray's keyboard listener fires it instead.
struct CaughtKey {
  int id;  // the action's hotkey id (what WM_HOTKEY carries)
  Hotkey h;
};

// Matches key events against the caught keys. A held key fires once: the repeats of its key-down are ignored until
// its key-up. Nothing here touches the OS, so it is tested on its own.
class KeyCatcher {
 public:
  // Replaces a key already caught under `id`.
  void add(int id, Hotkey h);
  void remove(int id);
  bool empty() const { return keys_.empty(); }
  // Bit id-1 for each caught id: the HotkeyAction index, as a mask.
  uint32_t id_mask() const;

  // One key event, with the modifiers held right now (MOD_*). Returns the id to fire, or 0. Only an exact match
  // (same key, same modifiers) fires.
  int on_key(UINT vk, UINT mods, bool down);

 private:
  std::vector<CaughtKey> keys_;
  std::vector<UINT> fired_;  // keys that fired and are still down
};

}  // namespace javil
