#include "core/widgets_logic.h"

#include <algorithm>
#include <cmath>

namespace javil {

int radio_move(int current, int count, int delta) {
  if (count <= 0) return 0;
  return ((current + delta) % count + count) % count;
}

int slider_value_from_x(int x, int track_l, int track_r, int min_value, int max_value, int step) {
  if (track_r <= track_l) return min_value;
  const double raw = double(max_value - min_value) * double(x - track_l) / double(track_r - track_l);
  const int snapped = min_value + int(std::lround(raw / step)) * step;
  return snapped < min_value ? min_value : snapped > max_value ? max_value : snapped;
}

int slider_value_from_x(int x, int track_l, int track_r) { return slider_value_from_x(x, track_l, track_r, 0, 100, 10); }

int slider_step(int value, int delta, int min_value, int max_value, int step) {
  const int v = value + delta * step;
  return v < min_value ? min_value : v > max_value ? max_value : v;
}

int focus_next(int current, int count, bool shift) { return radio_move(current, count, shift ? -1 : 1); }

int list_inverted_row(int selected, int hover) { return hover >= 0 ? hover : selected; }

int list_clamp_top(int top, int visible, int total) {
  if (visible <= 0) return 0;
  return std::clamp(top, 0, std::max(total - visible, 0));
}

int list_top_for(int top, int row, int visible, int total) {
  if (visible <= 0) return 0;
  if (row < top) top = row;
  else if (row >= top + visible) top = row - visible + 1;
  return list_clamp_top(top, visible, total);
}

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
