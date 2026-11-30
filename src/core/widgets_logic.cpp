#include "core/widgets_logic.h"

#include <cmath>

namespace javil {

int radio_move(int current, int count, int delta) {
  if (count <= 0) return 0;
  return ((current + delta) % count + count) % count;
}

int slider_value_from_x(int x, int track_l, int track_r) {
  if (track_r <= track_l) return 0;
  const double pct = 100.0 * double(x - track_l) / double(track_r - track_l);
  const int snapped = int(std::lround(pct / 10.0)) * 10;
  return snapped < 0 ? 0 : snapped > 100 ? 100 : snapped;
}

int focus_next(int current, int count, bool shift) { return radio_move(current, count, shift ? -1 : 1); }

int list_inverted_row(int selected, int hover) { return hover >= 0 ? hover : selected; }

bool caret_visible_at(uint64_t ms, bool animate) { return !animate || (ms / 500) % 2 == 0; }

KeyBoxOutcome on_key(KeyBoxState& s, UINT vk, UINT mods) {
  if (s.phase != KeyBoxState::Listening) return {};
  if (mods == 0 && vk == VK_ESCAPE) {
    s.phase = KeyBoxState::Idle;
    return {KeyBoxOutcome::Cancel, {}};
  }
  if (mods == 0 && vk == VK_BACK) {
    s.phase = KeyBoxState::Idle;
    return {KeyBoxOutcome::Clear, {}};
  }
  const Hotkey h{mods, vk};
  if (!hotkey_is_allowed(h)) return {};
  s.phase = KeyBoxState::Idle;
  return {KeyBoxOutcome::Propose, h};
}

}  // namespace javil
