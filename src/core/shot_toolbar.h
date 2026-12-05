#pragma once
// The editors' toolbar and live drawing's, as geometry free of any window or graphics API: which buttons each shows,
// left to right, and where they go on it, in cells of the scrolls' pixel art. shot_ui paints it and hit-tests menus.
#include <array>
#include <string>

#include "core/resolution.h"
#include "core/shot_model.h"

namespace javil {

// Clear is live drawing's only: the editors never show it (its rect stays empty), and live drawing shows Draw to
// Undo and Clear, without the output buttons.
enum class Btn { Draw, Marker, Text, Shape, Eraser, Undo, Save, Copy, Print, Google, Share, Close, Clear, Count };
constexpr int kBtnCount = int(Btn::Count);

ShotTool tool_of(Btn b);  // ShotTool::None for the action buttons
// "DRAW", "SAVE  CTRL+S", "CLEAR ALL", ...; in the GIF editor the actions say what they do with the GIF
// ("SAVE GIF  CTRL+S").
std::wstring button_tip(Btn b, bool gif = false);
// True for an action that closes the editor once it has worked: Copy in the screenshot editor (the copied picture is
// what the user came for), and Close. The GIF editor stays open after a copy.
bool closes_editor(Btn b, bool gif = false);

// The toolbar is one wide scroll kToolbarH cells tall; each button is a kToolbarBtnW-cell slot on it, kToolbarSep
// cells apart (kToolbarGroupExtra more after Undo), its rows kToolbarSlotTop up to kToolbarSlotBottom.
inline constexpr int kToolbarH = 24, kToolbarBtnW = 18, kToolbarSep = 3, kToolbarGroupExtra = 3;
inline constexpr int kToolbarSlotTop = 3, kToolbarSlotBottom = kToolbarH - 3;

// The buttons a toolbar shows, left to right: the editors' Draw to Close, or live drawing's tools, Undo and Clear.
struct ToolbarSlots {
  const Btn* b;
  int n;
  int group;  // the last slot of the editing group (Undo): a wider gap and a full-height line follow it
};
ToolbarSlots toolbar_slots(bool live);
int toolbar_slot_left(const ToolbarSlots& sl, int i);  // cells from the toolbar's left edge to slot i
int toolbar_cells_w(bool live = false);                // the toolbar's width in cells

// The scrolls' pixel size for a scale: 2 px per cell at 100 %, never less.
int toolbar_cell(float scale);
// Toolbar size for a scale (the live toolbar is shorter).
Size toolbar_size(float scale, bool live = false);
// Each button's rect on a toolbar laid out at `bar` (its top-left counts), empty for those it does not show.
std::array<RectI, kBtnCount> toolbar_buttons(RectI bar, int cell, bool live);
// The button under (x, y), or -1. A button whose rect is empty is never hit.
int toolbar_button_at(const std::array<RectI, kBtnCount>& buttons, int x, int y);

}  // namespace javil
