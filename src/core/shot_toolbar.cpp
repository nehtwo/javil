#include "core/shot_toolbar.h"

#include <algorithm>
#include <cmath>

#include "core/intro_logic.h"  // scroll_curl_width

namespace javil {

namespace {

constexpr Btn kEditorSlots[] = {Btn::Draw, Btn::Marker, Btn::Text,   Btn::Shape, Btn::Eraser, Btn::Undo,
                                Btn::Save, Btn::Copy,   Btn::Print,  Btn::Google, Btn::Share, Btn::Close};
constexpr Btn kLiveSlots[] = {Btn::Draw, Btn::Marker, Btn::Text, Btn::Shape, Btn::Eraser, Btn::Undo, Btn::Clear};

template <size_t N>
constexpr ToolbarSlots slots_of(const Btn (&b)[N]) {
  int g = 0;
  for (size_t i = 0; i < N; ++i)
    if (b[i] == Btn::Undo) g = int(i);
  return {b, int(N), g};
}

int bar_curl() { return scroll_curl_width(kToolbarH, true); }

}  // namespace

ShotTool tool_of(Btn b) {
  switch (b) {
    case Btn::Draw: return ShotTool::Draw;
    case Btn::Marker: return ShotTool::Marker;
    case Btn::Text: return ShotTool::Text;
    case Btn::Shape: return ShotTool::Shape;
    case Btn::Eraser: return ShotTool::Eraser;
    default: return ShotTool::None;
  }
}

bool closes_editor(Btn b, bool gif) { return b == Btn::Close || (b == Btn::Copy && !gif); }

std::wstring button_tip(Btn b, bool gif) {
  if (gif) {
    switch (b) {
      case Btn::Save: return L"SAVE GIF  CTRL+S";
      case Btn::Copy: return L"COPY GIF  CTRL+C";
      case Btn::Print: return L"PRINT THIS FRAME  CTRL+P";
      case Btn::Google: return L"SEARCH THIS FRAME ON GOOGLE  CTRL+G";
      case Btn::Share: return L"SHARE GIF";
      default: break;
    }
  }
  switch (b) {
    case Btn::Draw: return L"DRAW";
    case Btn::Marker: return L"MARKER / HIGHLIGHTER";
    case Btn::Text: return L"TEXT";
    case Btn::Shape: return L"LINES, ARROWS, SHAPES";
    case Btn::Eraser: return L"ERASER";
    case Btn::Undo: return L"UNDO  CTRL+Z";
    case Btn::Save: return L"SAVE  CTRL+S";
    case Btn::Copy: return L"COPY  CTRL+C";
    case Btn::Print: return L"PRINT  CTRL+P";
    case Btn::Google: return L"SEARCH SIMILAR ON GOOGLE  CTRL+G";
    case Btn::Share: return L"SHARE";
    case Btn::Close: return L"CLOSE  ESC";
    case Btn::Clear: return L"CLEAR ALL";
    default: return L"";
  }
}

ToolbarSlots toolbar_slots(bool live) { return live ? slots_of(kLiveSlots) : slots_of(kEditorSlots); }

int toolbar_slot_left(const ToolbarSlots& sl, int i) {
  return bar_curl() + 2 + i * (kToolbarBtnW + kToolbarSep) + (i > sl.group ? kToolbarGroupExtra : 0);
}

int toolbar_cells_w(bool live) {
  const ToolbarSlots sl = toolbar_slots(live);
  return toolbar_slot_left(sl, sl.n - 1) + kToolbarBtnW + bar_curl() + 2;
}

int toolbar_cell(float scale) { return std::max(2, int(std::lround(2.0f * scale))); }

Size toolbar_size(float scale, bool live) {
  const int cell = toolbar_cell(scale);
  return {toolbar_cells_w(live) * cell, (kToolbarH + 2) * cell};  // the scroll and its two shadow rows
}

std::array<RectI, kBtnCount> toolbar_buttons(RectI bar, int cell, bool live) {
  std::array<RectI, kBtnCount> out{};
  const ToolbarSlots sl = toolbar_slots(live);
  for (int i = 0; i < sl.n; ++i) {
    const int x = bar.l + toolbar_slot_left(sl, i) * cell;
    out[size_t(sl.b[i])] = {x, bar.t + kToolbarSlotTop * cell, x + kToolbarBtnW * cell,
                            bar.t + kToolbarSlotBottom * cell};
  }
  return out;
}

int toolbar_button_at(const std::array<RectI, kBtnCount>& buttons, int x, int y) {
  for (int i = 0; i < kBtnCount; ++i) {
    const RectI r = buttons[size_t(i)];
    if (x >= r.l && x < r.r && y >= r.t && y < r.b) return i;
  }
  return -1;
}

}  // namespace javil
