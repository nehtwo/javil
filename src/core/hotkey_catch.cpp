#include "core/hotkey_catch.h"

#include <algorithm>

namespace javil {

void KeyCatcher::add(int id, Hotkey h) {
  remove(id);
  keys_.push_back({id, h});
}

void KeyCatcher::remove(int id) {
  keys_.erase(std::remove_if(keys_.begin(), keys_.end(), [id](const CaughtKey& k) { return k.id == id; }),
              keys_.end());
}

uint32_t KeyCatcher::id_mask() const {
  uint32_t m = 0;
  for (const CaughtKey& k : keys_)
    if (k.id >= 1 && k.id <= 32) m |= 1u << (k.id - 1);
  return m;
}

int KeyCatcher::on_key(UINT vk, UINT mods, bool down) {
  const auto it = std::find(fired_.begin(), fired_.end(), vk);
  if (!down) {
    if (it != fired_.end()) fired_.erase(it);
    return 0;
  }
  if (it != fired_.end()) return 0;  // auto-repeat of a press that already fired
  for (const CaughtKey& k : keys_) {
    if (k.h.vk == vk && k.h.mods == mods) {
      fired_.push_back(vk);
      return k.id;
    }
  }
  return 0;
}

}  // namespace javil
