#pragma once
// The editors' toolbar and live drawing's, as geometry free of any window or graphics API: which buttons each shows,
// left to right, and where they go on it, in design px. core/toolbar_art.h draws it; shot_ui paints it and hit-tests menus.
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

// The toolbar is a framed plate kToolbarH design px tall: a face from the Annunciation at either end, kToolbarEnd wide
// with the frame, and between them the buttons side by side, kToolbarBtnW each (kToolbarGroupGap more after Undo).
inline constexpr int kToolbarH = 52, kToolbarEnd = 62, kToolbarBtnW = 40, kToolbarGroupGap = 8;
inline constexpr int kToolbarFrame = 4;  // the buttons fill the height inside it

// The buttons a toolbar shows, left to right: the editors' Draw to Close, or live drawing's tools, Undo and Clear.
struct ToolbarSlots {
  const Btn* b;
  int n;
  int group;  // the last slot of the editing group (Undo): a wider gap and a full-height line follow it
};
ToolbarSlots toolbar_slots(bool live);
int toolbar_slot_left(const ToolbarSlots& sl, int i);  // design px from the toolbar's left edge to slot i
int toolbar_design_w(bool live = false);               // the toolbar's width in design px

// Its fine lines only stay even at some sizes, so a screen's scale is taken to the nearest of 1, 1.5, 2, 3 and 4 px for
// each design px.
float toolbar_zoom(float scale);
int zoomed(int v, float zoom);

// The line width of the menus' controls and the timeline's handles: 2 px at 100 %, never less.
int toolbar_cell(float scale);
// Toolbar size for a scale (the live toolbar is shorter).
Size toolbar_size(float scale, bool live = false);
// Each button's rect on a toolbar laid out at `bar` (its top-left counts), empty for those it does not show.
std::array<RectI, kBtnCount> toolbar_buttons(RectI bar, float zoom, bool live);
// The button under (x, y), or -1. A button whose rect is empty is never hit.
int toolbar_button_at(const std::array<RectI, kBtnCount>& buttons, int x, int y);

}  // namespace javil
