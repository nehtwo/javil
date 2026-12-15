#pragma once
#include <windows.h>

#include <cstdint>

#include "core/hotkey.h"

namespace javil {

int radio_move(int current, int count, int delta);                 // wraps
int slider_value_from_x(int x, int track_l, int track_r);          // 0..100, nearest 10, clamped
// The same for any range: the nearest multiple of `step` from `min_value`, within min_value..max_value.
int slider_value_from_x(int x, int track_l, int track_r, int min_value, int max_value, int step);
// One keyboard step (delta -1 or 1) from `value`, clamped to the range.
int slider_step(int value, int delta, int min_value, int max_value, int step);
int focus_next(int current, int count, bool shift);                // wraps
// The one ListPopup row drawn inverted: the hovered row, else the selected one (-1: none).
int list_inverted_row(int selected, int hover);

// A list that shows `visible` of `total` rows from row `top`: `top` kept in range, or moved the least that brings `row`
// into view.
int list_clamp_top(int top, int visible, int total);
int list_top_for(int top, int row, int visible, int total);

struct KeyBoxState {
  enum Phase { Idle, Listening };
  Phase phase = Idle;
};

struct KeyBoxOutcome {
  enum Kind { None, Cancel, Clear, Propose };
  Kind kind = None;
  Hotkey hotkey{};
};

// 1 Hz caret: visible for the first half of each second of listening; always visible when animate is false.
bool caret_visible_at(uint64_t ms_since_listen, bool animate);

// Feeds one key-down while listening. Esc cancels, Backspace clears, modifier-only or disallowed combos keep
// listening (None). Cancel, Clear and Propose return the state to Idle.
KeyBoxOutcome on_key(KeyBoxState& s, UINT vk, UINT mods);

}  // namespace javil
