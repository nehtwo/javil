#include "core/shot_toolbar.h"

#include <algorithm>
#include <cmath>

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
  return kToolbarEnd + i * kToolbarBtnW + (i > sl.group ? kToolbarGroupGap : 0);
}

int toolbar_design_w(bool live) {
  const ToolbarSlots sl = toolbar_slots(live);
  return toolbar_slot_left(sl, sl.n - 1) + kToolbarBtnW + kToolbarEnd;
}

float toolbar_zoom(float scale) {
  return scale < 1.25f ? 1.0f : scale < 1.75f ? 1.5f : scale < 2.5f ? 2.0f : scale < 3.5f ? 3.0f : 4.0f;
}

int zoomed(int v, float zoom) { return int(std::lround(float(v) * zoom)); }

int toolbar_cell(float scale) { return std::max(2, int(std::lround(2.0f * scale))); }

Size toolbar_size(float scale, bool live) {
  const float z = toolbar_zoom(scale);
  return {zoomed(toolbar_design_w(live), z), zoomed(kToolbarH, z)};
}

std::array<RectI, kBtnCount> toolbar_buttons(RectI bar, float zoom, bool live) {
  std::array<RectI, kBtnCount> out{};
  const ToolbarSlots sl = toolbar_slots(live);
  for (int i = 0; i < sl.n; ++i) {
    const int x = toolbar_slot_left(sl, i);
    out[size_t(sl.b[i])] = {bar.l + zoomed(x, zoom), bar.t + zoomed(kToolbarFrame, zoom),
                            bar.l + zoomed(x + kToolbarBtnW, zoom), bar.t + zoomed(kToolbarH - kToolbarFrame, zoom)};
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
