#include "shot/shot_ui.h"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <map>

#include "core/dither.h"
#include "core/intro_logic.h"
#include "core/pixelart.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

// The toolbar is one wide scroll kBarH cells tall; each button is a kBtnW-cell slot on it, kSep cells apart with a
// dithered line in the gap (and kGroupExtra more between the tools and the actions). Icons are drawn in cells.
constexpr int kBarH = 24, kBtnW = 18, kSep = 3, kGroupExtra = 3;
constexpr int kIconW = 16, kIconH = 14;
constexpr int kSlotTop = 3, kSlotBottom = kBarH - 3;  // rows of each button's slot

// The buttons each toolbar shows, left to right. The editors: Draw to Close; live drawing: the tools, Undo, Clear.
constexpr Btn kEditorSlots[] = {Btn::Draw, Btn::Marker, Btn::Text,   Btn::Shape, Btn::Eraser, Btn::Undo,
                                Btn::Save, Btn::Copy,   Btn::Print,  Btn::Google, Btn::Share, Btn::Close};
constexpr Btn kLiveSlots[] = {Btn::Draw, Btn::Marker, Btn::Text, Btn::Shape, Btn::Eraser, Btn::Undo, Btn::Clear};
struct Slots {
  const Btn* b;
  int n;
  int group;  // the last slot of the editing group (Undo): a wider gap and a full-height line follow it
};
template <size_t N>
constexpr Slots slots_of(const Btn (&b)[N]) {
  int g = 0;
  for (size_t i = 0; i < N; ++i)
    if (b[i] == Btn::Undo) g = int(i);
  return {b, int(N), g};
}
Slots slots(bool live) { return live ? slots_of(kLiveSlots) : slots_of(kEditorSlots); }

int bar_curl() { return scroll_curl_width(kBarH, true); }
int slot_left(const Slots& sl, int i) {  // cells from the toolbar's left edge to slot i
  return bar_curl() + 2 + i * (kBtnW + kSep) + (i > sl.group ? kGroupExtra : 0);
}
int bar_cells_w(bool live = false) {
  const Slots sl = slots(live);
  return slot_left(sl, sl.n - 1) + kBtnW + bar_curl() + 2;
}
bool rects_meet(RectI a, RectI b) {
  return a.w() > 0 && a.h() > 0 && b.w() > 0 && b.h() > 0 && a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b;
}
constexpr int kMenuW = 400;                 // design px
constexpr int kRowH = 26;                   // design px
constexpr int kLabelW = 78;                 // design px

// 16 x 14 pixel icons, '#' inked, one per button in Btn order.
constexpr const char* kIcons[kBtnCount][14] = {
    {".........###....", "........#####...", ".......#..####..", "......#..#####..", ".....#..#####...", "....#..#####....", "...#..#####.....", "..#..#####......", "..#.#####.......", ".#.#####........", ".#..###.........", ".##.#...........", ".###............", "................"},  // draw
    {"..........####..", ".........######.", "........######..", ".......######...", "......######....", ".....######.....", ".....#####......", "....#.###.......", "...#...#........", "...####.........", "................", "################", "################", "................"},  // marker
    {"..############..", "..############..", "..##...##...##..", "..#....##....#..", ".......##.......", ".......##.......", ".......##.......", ".......##.......", ".......##.......", ".......##.......", ".......##.......", ".....######.....", ".....######.....", "................"},  // text
    {"#######.........", "#.....#.........", "#.....#.........", "#.....#.........", "#.....#..#####..", "#######.##...##.", ".......##.....##", ".......#.......#", ".......#.......#", ".......#.......#", ".......##.....##", "........##...##.", ".........#####..", "................"},  // shape
    {".........####...", "........#....#..", ".......#.....##.", "......#.....###.", ".....#.....###..", "....#######.##..", "...#########....", "..#########.....", "..########......", "...######.......", "................", ".....###########", "................", "................"},  // eraser
    {".....#..........", "....##..........", "...###########..", "..############..", "...###......###.", "....##.......##.", ".....#.......##.", ".............##.", ".............##.", "............###.", ".....#########..", ".....########...", "................", "................"},  // undo
    {"###########.....", "#.##.....###....", "#.##.....#.##...", "#.##.....#..##..", "#.#######....#..", "#............#..", "#.##########.#..", "#.#........#.#..", "#.#........#.#..", "#.#........#.#..", "#.#........#.#..", "##############..", "................", "................"},  // save
    {"....##########..", "....#........#..", "....#........#..", "##########...#..", "#........#...#..", "#........#...#..", "#.######.#...#..", "#........#####..", "#.######.#......", "#........#......", "#.####...#......", "#........#......", "##########......", "................"},  // copy
    {"....########....", "....#......#....", "....#......#....", "################", "#..............#", "#..........##..#", "#..............#", "################", "..#..........#..", "..#.########.#..", "..#..........#..", "..#.######...#..", "..############..", "................"},  // print
    {"....######......", "..##......##....", ".#..........#...", ".#....####..#...", "#....#.......#..", "#....#.###...#..", "#....#...#...#..", ".#....###...#...", ".#..........#...", "..##......####..", "....######..###.", ".............###", "..............##", "................"},  // google
    {".......##.......", "......####......", ".....######.....", "....##.##.##....", ".......##.......", ".......##.......", ".......##.......", "##.....##.....##", "##............##", "##............##", "##............##", "################", "################", "................"},  // share
    {"##...........##.", "###.........###.", ".###.......###..", "..###.....###...", "...###...###....", "....###.###.....", ".....#####......", ".....#####......", "....###.###.....", "...###...###....", "..###.....###...", ".###.......###..", "###.........###.", "##...........##."},  // close
    {"......####......", "..############..", "..############..", "................", "...##########...", "...#..#..#..#...", "...#..#..#..#...", "...#..#..#..#...", "...#..#..#..#...", "...#..#..#..#...", "...#..#..#..#...", "...#..#..#..#...", "...##########...", "................"},  // clear
};

// 9 x 7 icons for the shape, line-style and arrowhead chips.
constexpr const char* kShapeIcons[9][7] = {
    {"........#", ".......#.", ".....##..", "...##....", "..#......", ".#.......", "#........"},
    {".....####", "......###", ".....#..#", "...##....", "..#......", ".#.......", "#........"},
    {".....####", "......###", ".....#..#", "...##....", "#..#.....", "###......", "####....."},
    {"#########", "#.......#", "#.......#", "#.......#", "#.......#", "#.......#", "#########"},
    {".#######.", "#.......#", "#.......#", "#.......#", "#.......#", "#.......#", ".#######."},
    {"..#####..", ".#.....#.", "#.......#", "#.......#", "#.......#", ".#.....#.", "..#####.."},
    {"....#....", "...#.#...", "...#.#...", "..#...#..", "..#...#..", ".#.....#.", "#########"},
    {"....#....", "...#.#...", "..#...#..", ".#.....#.", "..#...#..", "...#.#...", "....#...."},
    {"....#....", "...###...", "#########", ".#######.", "..##.##..", ".##...##.", "#.......#"},
};
constexpr const char* kLineIcons[4][7] = {
    {".........", ".........", ".........", "#########", ".........", ".........", "........."},
    {".........", ".........", ".........", "###..###.", ".........", ".........", "........."},
    {".........", ".........", ".........", "#.#.#.#.#", ".........", ".........", "........."},
    {".........", ".........", ".........", "###.#.###", ".........", ".........", "........."},
};
constexpr const char* kHeadIcons[3][7] = {
    {".....#...", ".....##..", "#########", "#########", ".....##..", ".....#...", "........."},
    {".....#...", "......#..", "#########", "......#..", ".....#...", ".........", "........."},
    {"......#..", ".......#.", "########.", ".......#.", "......#..", ".........", "........."},
};

int brightness(Rgb c) { return 2126 * c.r + 7152 * c.g + 722 * c.b; }
Rgb lightest(const Palette& p) { return brightness(p.highlight) >= brightness(p.base) ? p.highlight : p.base; }
Rgb darkest(const Palette& p) { return brightness(p.highlight) >= brightness(p.base) ? p.base : p.highlight; }

int S(float scale, int v) { return int(std::lround(float(v) * scale)); }

std::vector<std::wstring> chip_labels(ShotTool tool, int row) {
  switch (tool) {
    case ShotTool::Draw:
      if (row == 0) return {L"ROUND", L"CALLIG", L"PENCIL", L"DITHER"};
      break;
    case ShotTool::Marker:
      if (row == 0) return {L"MARKER", L"HIGHLIGHT"};
      break;
    case ShotTool::Text:
      if (row == 2) return {L"BOLD", L"ITALIC"};
      break;
    case ShotTool::Shape:
      if (row == 4) return {L"OUTLINE", L"FILLED"};
      break;
    case ShotTool::Eraser:
      if (row == 1) return {L"PARTS", L"WHOLE"};
      break;
    default: break;
  }
  return {};  // icon chips
}

// Icon chips: the shape, line-style and arrowhead rows of the Shape tool.
const char* const* chip_icon(ShotTool tool, int row, int i) {
  if (tool != ShotTool::Shape) return nullptr;
  if (row == 0) return kShapeIcons[i];
  if (row == 1) return kLineIcons[i];
  if (row == 2) return kHeadIcons[i];
  return nullptr;
}

TextStyle label_style(float scale) { return {11.0f * scale, true, TextStyle::Left}; }
TextStyle chip_style(float scale) { return {10.5f * scale, true, TextStyle::Center}; }

// Chip rects within a row's control area: text chips fit their label, icon chips are square-ish.
std::vector<RectI> chip_rects(const ShotUi& ui, ShotTool tool, int row, RectI area, int count) {
  std::vector<RectI> out;
  const auto labels = chip_labels(tool, row);
  const int h = S(ui.scale, 20), gap = S(ui.scale, 4);
  int x = area.l;
  const int y = area.t + (area.h() - h) / 2;
  for (int i = 0; i < count; ++i) {
    const int w = labels.empty() ? S(ui.scale, 24) : S(ui.scale, int(labels[size_t(i)].size()) * 7 + 12);
    out.push_back({x, y, x + w, y + h});
    x += w + gap;
  }
  return out;
}

RectI swatch_rect(const ShotUi& ui, RectI area, int i) {  // i == kSwatchCount: the custom colour
  const int s = S(ui.scale, 15), gap = S(ui.scale, 3);
  const int x = area.l + i * (s + gap), y = area.t + (area.h() - s) / 2;
  return {x, y, x + s, y + s};
}

// Slider track span within the control area (the value is written to its right).
void slider_span(const ShotUi& ui, RectI area, int& x0, int& x1) {
  x0 = area.l + S(ui.scale, 6);
  x1 = area.r - S(ui.scale, 52);
}

std::vector<uint32_t> scroll_pixels(const ScrollCells& sc, const Palette& pal, bool inverted) {
  const Rgb dark = darkest(pal), light = lightest(pal);
  const uint32_t colours[4] = {0u, bgra(inverted ? light : dark), bgra(pal.dither), bgra(inverted ? dark : light)};
  std::vector<uint32_t> px(sc.px.size());
  for (size_t i = 0; i < sc.px.size(); ++i) px[i] = colours[sc.px[i]];
  return px;
}

IDWriteTextFormat* font_format(const std::wstring& family, float size) {
  static std::map<std::pair<std::wstring, int>, ComPtr<IDWriteTextFormat>> cache;
  const auto key = std::make_pair(family, int(size * 10));
  auto it = cache.find(key);
  if (it != cache.end()) return it->second.Get();
  ComPtr<IDWriteTextFormat> f;
  if (!Gfx::dwrite() || FAILED(Gfx::dwrite()->CreateTextFormat(family.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                              size, L"en-us", &f)))
    return nullptr;
  f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  if (cache.size() > 400) cache.clear();
  return cache.emplace(key, f).first->second.Get();
}

int font_row_h(const ShotUi& ui) { return S(ui.scale, 24); }
constexpr int kFontRows = 11;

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

Rgb swatch(int i) {
  static constexpr Rgb kSwatches[kSwatchCount] = {
      {0x00, 0x00, 0x00}, {0xFF, 0xFF, 0xFF}, {0x9E, 0x9E, 0x9E}, {0xE5, 0x39, 0x35}, {0xFB, 0x8C, 0x00},
      {0xFF, 0xEB, 0x3B}, {0x43, 0xA0, 0x47}, {0x00, 0xAC, 0xC1}, {0x1E, 0x88, 0xE5}, {0x8E, 0x24, 0xAA},
      {0xEC, 0x40, 0x7A}, {0x79, 0x55, 0x48}};
  return kSwatches[std::clamp(i, 0, kSwatchCount - 1)];
}

std::vector<MenuRow> menu_rows(ShotTool tool) {
  switch (tool) {
    case ShotTool::Draw:
      return {{RowKind::Chips, L"BRUSH", 4},
              {RowKind::Slider, L"SIZE", 0, 1, 40},
              {RowKind::Swatches, L"COLOUR"},
              {RowKind::Slider, L"OPACITY", 0, 0.1f, 1, true},
              {RowKind::Slider, L"SMOOTH", 0, 0, 1, true}};
    case ShotTool::Marker:
      return {{RowKind::Chips, L"TYPE", 2},
              {RowKind::Slider, L"SIZE", 0, 4, 48},
              {RowKind::Swatches, L"COLOUR"},
              {RowKind::Slider, L"OPACITY", 0, 0.1f, 1, true}};
    case ShotTool::Text:
      return {{RowKind::Font, L"FONT"},
              {RowKind::Slider, L"SIZE", 0, 8, 120},
              {RowKind::Chips, L"STYLE", 2},
              {RowKind::Swatches, L"COLOUR"},
              {RowKind::Slider, L"OPACITY", 0, 0.1f, 1, true}};
    case ShotTool::Shape:
      return {{RowKind::Chips, L"SHAPE", 9},
              {RowKind::Chips, L"LINE", 4},
              {RowKind::Chips, L"ARROW", 3},
              {RowKind::Slider, L"THICK", 0, 1, 24},
              {RowKind::Chips, L"FILL", 2},
              {RowKind::Swatches, L"COLOUR"},
              {RowKind::Slider, L"OPACITY", 0, 0.1f, 1, true}};
    case ShotTool::Eraser: return {{RowKind::Slider, L"SIZE", 0, 4, 80}, {RowKind::Chips, L"ERASE", 2}};
    default: return {};
  }
}

int chip_value(const ShotSettings& s, ShotTool tool, int row) {
  switch (tool) {
    case ShotTool::Draw: return int(s.draw.brush);
    case ShotTool::Marker: return int(s.marker.type);
    case ShotTool::Text: return (s.text.bold ? 1 : 0) | (s.text.italic ? 2 : 0);  // toggles: a bit each
    case ShotTool::Shape:
      if (row == 0) return int(s.shape.kind);
      if (row == 1) return int(s.shape.line);
      if (row == 2) return int(s.shape.head);
      return s.shape.filled ? 1 : 0;
    case ShotTool::Eraser: return s.eraser.whole ? 1 : 0;
    default: return 0;
  }
}

void set_chip(ShotSettings& s, ShotTool tool, int row, int chip) {
  switch (tool) {
    case ShotTool::Draw: s.draw.brush = BrushType(chip); break;
    case ShotTool::Marker: {
      const MarkerType t = MarkerType(chip);
      if (t != s.marker.type) {  // each type starts from its own look
        s.marker.type = t;
        if (t == MarkerType::Highlighter) {
          s.marker.size = std::max(s.marker.size, 14.0f);
          s.marker.opacity = 0.45f;
        } else {
          s.marker.opacity = 0.9f;
        }
      }
      break;
    }
    case ShotTool::Text:
      if (chip == 0) s.text.bold = !s.text.bold;
      else s.text.italic = !s.text.italic;
      break;
    case ShotTool::Shape:
      if (row == 0) s.shape.kind = ShapeKind(chip);
      else if (row == 1) s.shape.line = LineStyle(chip);
      else if (row == 2) s.shape.head = ArrowHead(chip);
      else s.shape.filled = chip == 1;
      break;
    case ShotTool::Eraser: s.eraser.whole = chip == 1; break;
    default: break;
  }
}

float slider_value(const ShotSettings& s, ShotTool tool, int row) {
  switch (tool) {
    case ShotTool::Draw: return row == 1 ? s.draw.size : row == 3 ? s.draw.opacity : s.draw.smooth;
    case ShotTool::Marker: return row == 1 ? s.marker.size : s.marker.opacity;
    case ShotTool::Text: return row == 1 ? s.text.size : s.text.opacity;
    case ShotTool::Shape: return row == 3 ? s.shape.thickness : s.shape.opacity;
    case ShotTool::Eraser: return s.eraser.size;
    default: return 0;
  }
}

void set_slider(ShotSettings& s, ShotTool tool, int row, float v) {
  switch (tool) {
    case ShotTool::Draw:
      if (row == 1) s.draw.size = std::round(v);
      else if (row == 3) s.draw.opacity = v;
      else s.draw.smooth = v;
      break;
    case ShotTool::Marker:
      if (row == 1) s.marker.size = std::round(v);
      else s.marker.opacity = v;
      break;
    case ShotTool::Text:
      if (row == 1) s.text.size = std::round(v);
      else s.text.opacity = v;
      break;
    case ShotTool::Shape:
      if (row == 3) s.shape.thickness = std::round(v);
      else s.shape.opacity = v;
      break;
    case ShotTool::Eraser: s.eraser.size = std::round(v); break;
    default: break;
  }
}

Rgb colour_value(const ShotSettings& s, ShotTool tool) {
  switch (tool) {
    case ShotTool::Draw: return s.draw.colour;
    case ShotTool::Marker: return s.marker.colour;
    case ShotTool::Text: return s.text.colour;
    case ShotTool::Shape: return s.shape.colour;
    default: return {};
  }
}

void set_colour(ShotSettings& s, ShotTool tool, Rgb c) {
  switch (tool) {
    case ShotTool::Draw: s.draw.colour = c; break;
    case ShotTool::Marker: s.marker.colour = c; break;
    case ShotTool::Text: s.text.colour = c; break;
    case ShotTool::Shape: s.shape.colour = c; break;
    default: break;
  }
}

Size toolbar_size(float scale, bool live) {
  const int cell = std::max(2, int(std::lround(2.0f * scale)));
  return {bar_cells_w(live) * cell, (kBarH + 2) * cell};  // the scroll and its two shadow rows
}

void layout_toolbar(ShotUi& ui, RectI selection, RectI screen, float scale) {
  ui.scale = scale;
  ui.cell = std::max(2, int(std::lround(2.0f * scale)));
  ui.screen = screen;
  const Size sz = toolbar_size(scale, ui.live);
  ui.bar = place_toolbar(selection, screen, sz.w, sz.h, S(scale, 10));
  ui.buttons.fill({});
  const Slots sl = slots(ui.live);
  for (int i = 0; i < sl.n; ++i) {
    const int x = ui.bar.l + slot_left(sl, i) * ui.cell;
    ui.buttons[size_t(sl.b[i])] = {x, ui.bar.t + kSlotTop * ui.cell, x + kBtnW * ui.cell,
                                   ui.bar.t + kSlotBottom * ui.cell};
  }
  if (ui.gif) {
    // Cells from the timeline's left edge: the play slot, the strip (whatever is left), the time and two chips.
    const int c = ui.cell, w = bar_cells_w();
    constexpr int kTimeW = 52, kLowW = 20, kHighW = 22, kChipGap = 2;
    ui.gif_bar = place_timeline(selection, screen, ui.bar, sz.w, sz.h, S(scale, 10));
    const int l = ui.gif_bar.l, t = ui.gif_bar.t + kSlotTop * c, b = ui.gif_bar.t + kSlotBottom * c;
    int x = bar_curl() + 2;
    ui.gif_play = {l + x * c, t, l + (x + kBtnW) * c, b};
    x += kBtnW + kSep;
    const int right = w - bar_curl() - 2;
    const int high_l = right - kHighW, low_l = high_l - kChipGap - kLowW, time_l = low_l - kSep - kTimeW;
    ui.gif_strip = {l + x * c, t, l + (time_l - kSep) * c, b};
    ui.gif_time = {l + time_l * c, t, l + (time_l + kTimeW) * c, b};
    ui.gif_low = {l + low_l * c, t, l + (low_l + kLowW) * c, b};
    ui.gif_high = {l + high_l * c, t, l + right * c, b};
  }
  if (ui.menu_tool != ShotTool::None) layout_menu(ui, ui.menu_tool);
}

namespace {

// The strip's frame positions: inset so the trim handles at either end stay on it.
void strip_span(const ShotUi& ui, int& x0, int& x1) {
  x0 = ui.gif_strip.l + 3 * ui.cell;
  x1 = ui.gif_strip.r - 3 * ui.cell;
}

int strip_x(const ShotUi& ui, int count, int i) {
  int x0, x1;
  strip_span(ui, x0, x1);
  if (count <= 1) return x0;
  return x0 + int(std::lround(double(x1 - x0) * double(i) / double(count - 1)));
}

// 16 x 14 play and pause icons.
constexpr const char* kPlayIcon[14] = {"....#...........", "....##..........", "....###.........", "....####........",
                                       "....#####.......", "....######......", "....#######.....", "....#######.....",
                                       "....######......", "....#####.......", "....####........", "....###.........",
                                       "....##..........", "....#..........."};
constexpr const char* kPauseIcon[14] = {"...####..####...", "...####..####...", "...####..####...", "...####..####...",
                                        "...####..####...", "...####..####...", "...####..####...", "...####..####...",
                                        "...####..####...", "...####..####...", "...####..####...", "...####..####...",
                                        "...####..####...", "...####..####..."};

}  // namespace

int gif_strip_frame(const ShotUi& ui, int count, int x) {
  if (count <= 1) return 0;
  int x0, x1;
  strip_span(ui, x0, x1);
  const double t = double(x - x0) / double(std::max(1, x1 - x0));
  return std::clamp(int(std::lround(t * double(count - 1))), 0, count - 1);
}

GifHit hit_gif_bar(const ShotUi& ui, const GifBarState& st, int x, int y) {
  if (!ui.gif) return GifHit::None;
  auto in = [&](RectI r) { return x >= r.l && x < r.r && y >= r.t && y < r.b; };
  if (in(ui.gif_play)) return GifHit::Play;
  if (in(ui.gif_low)) return GifHit::Low;
  if (in(ui.gif_high)) return GifHit::High;
  if (in(ui.gif_strip)) {
    // The nearer trim handle when the pointer is within a few cells of one (the end one when they meet and the
    // pointer is past them, so they can always be pulled apart).
    const int reach = 3 * ui.cell;
    const int fx = strip_x(ui, st.count, st.first), lx = strip_x(ui, st.count, st.last);
    const int df = std::abs(x - fx), dl = std::abs(x - lx);
    if (std::min(df, dl) <= reach) return df < dl || (df == dl && x < fx) ? GifHit::First : GifHit::Last;
    return GifHit::Strip;
  }
  if (in(ui.gif_bar)) return GifHit::Body;
  return GifHit::None;
}

void paint_gif_bar(Gfx& g, const ShotUi& ui, const Palette& pal, const GifBarState& st, GifHit hover) {
  if (!ui.gif || ui.gif_bar.w() <= 0) return;
  const ScrollCells sc = scroll_cells(1.0f, bar_cells_w(), kBarH, true);
  g.pixels(291, sc.w, sc.h, scroll_pixels(sc, pal, false), float(ui.gif_bar.l), float(ui.gif_bar.t), float(ui.cell));
  const Rgb dark = darkest(pal), light = lightest(pal);
  const int c = ui.cell;
  // Play / pause: a plate like the toolbar's buttons.
  {
    const RectI p = ui.gif_play;
    if (hover == GifHit::Play) g.fill(p, pal.dither);
    else g.fill({p.l + c, p.t + c, p.r - c, p.b - c}, light);
    const char* const* icon = st.playing ? kPauseIcon : kPlayIcon;
    const int ix = p.l + (p.w() - kIconW * c) / 2, iy = p.t + (p.h() - kIconH * c) / 2;
    for (int y = 0; y < kIconH; ++y)
      for (int x = 0; x < kIconW; ++x)
        if (icon[y][x] == '#') g.fill({ix + x * c, iy + y * c, ix + (x + 1) * c, iy + (y + 1) * c}, dark);
  }
  // The strip: the trimmed-away ends in the dither colour, the kept part plain, the playhead and two handles dark.
  {
    const RectI s = ui.gif_strip;
    g.fill({s.l + c, s.t + c, s.r - c, s.b - c}, pal.dither);
    const int a = strip_x(ui, st.count, st.first), b = strip_x(ui, st.count, st.last);
    g.fill({a, s.t + c, std::max(a + c, b), s.b - c}, light);
    g.frame(s, dark, std::max(1, c / 2));
    const int px = strip_x(ui, st.count, st.cur);
    g.fill({px - c / 2, s.t + 2 * c, px - c / 2 + c, s.b - 2 * c}, dark);
    auto handle = [&](int x, bool left, bool hot) {
      const int hw = hot ? 3 * c : 2 * c;
      g.fill({x - hw / 2, s.t, x - hw / 2 + hw, s.b}, dark);
      // A small foot top and bottom, pointing into the kept part.
      const int fx = left ? x : x - 4 * c;
      g.fill({fx, s.t, fx + 4 * c, s.t + c}, dark);
      g.fill({fx, s.b - c, fx + 4 * c, s.b}, dark);
    };
    handle(a, true, hover == GifHit::First);
    handle(b, false, hover == GifHit::Last);
  }
  // The time: where the playhead is in the kept part, and the kept part's length.
  {
    const RectI t = ui.gif_time;
    g.fill({t.l + c, t.t + c, t.r - c, t.b - c}, light);
    const int at = std::clamp(st.cur, st.first, st.last) - st.first;
    const std::wstring text = gif_time(frame_time_ms(at)) + L" / " + gif_time(frame_time_ms(st.last - st.first + 1));
    g.text(text, t, dark, chip_style(ui.scale));
  }
  // LOW / HIGH.
  auto chip = [&](RectI r, const wchar_t* label, bool sel, bool hov) {
    g.fill(r, sel ? dark : hov ? pal.dither : light);
    g.frame(r, dark, std::max(1, c / 2));
    g.text(label, r, sel ? light : dark, chip_style(ui.scale));
  };
  chip(ui.gif_low, L"LOW", st.quality == GifQuality::Low, hover == GifHit::Low);
  chip(ui.gif_high, L"HIGH", st.quality == GifQuality::High, hover == GifHit::High);
}

std::wstring gif_tip(GifHit h) {
  switch (h) {
    case GifHit::Play: return L"PLAY / PAUSE  SPACE";
    case GifHit::Strip: return L"PICK A FRAME  LEFT / RIGHT";
    case GifHit::First: return L"TRIM THE START";
    case GifHit::Last: return L"TRIM THE END";
    case GifHit::Low: return L"LOW: 10 FPS, UP TO 640 PX";
    case GifHit::High: return L"HIGH: 15 FPS, UP TO 1280 PX";
    default: return L"";
  }
}

void layout_menu(ShotUi& ui, ShotTool tool) {
  ui.menu_tool = tool;
  ui.row_rects.clear();
  ui.fonts_open = false;
  if (tool == ShotTool::None) {
    ui.menu = {};
    return;
  }
  const auto rows = menu_rows(tool);
  const int w = S(ui.scale, kMenuW) / ui.cell * ui.cell;
  const int pad_y = S(ui.scale, 12);
  const int h = (int(rows.size()) * S(ui.scale, kRowH) + 2 * pad_y) / ui.cell * ui.cell + ui.cell;
  ui.menu = place_menu(ui.bar, ui.screen, w, h, S(ui.scale, 6));
  if (rects_meet(ui.menu, ui.keep_clear)) {
    // Live drawing: off the REC bar. The other side of the toolbar, else above or below the bar, else beside it.
    const RectI k = ui.keep_clear, m = ui.menu;
    const int g = S(ui.scale, 6);
    auto at = [&](int l, int t) { return RectI{l, t, l + w, t + h}; };
    const bool below = m.t >= ui.bar.b;
    ui.menu = first_clear({m, at(m.l, below ? ui.bar.t - g - h : ui.bar.b + g), at(m.l, k.t - g - h),
                           at(m.l, k.b + g), at(k.l - g - w, m.t), at(k.r + g, m.t)},
                          {k, ui.bar}, ui.screen);
  }
  const int cw = scroll_curl_width(ui.menu.h() / ui.cell, true);
  const int l = ui.menu.l + (cw + 3) * ui.cell + S(ui.scale, kLabelW), r = ui.menu.r - (cw + 3) * ui.cell;
  int y = ui.menu.t + pad_y;
  for (size_t i = 0; i < rows.size(); ++i) {
    ui.row_rects.push_back({l, y, r, y + S(ui.scale, kRowH)});
    y += S(ui.scale, kRowH);
  }
}

UiHit hit_ui(const ShotUi& ui, const ShotSettings& s, int x, int y) {
  auto in = [&](RectI r) { return x >= r.l && x < r.r && y >= r.t && y < r.b; };
  UiHit h;
  if (ui.fonts_open && in(ui.font_list)) {
    const int row = (y - ui.font_list.t - S(ui.scale, 4)) / font_row_h(ui);
    h.kind = UiHit::FontRow;
    h.index = std::clamp(ui.font_top + row, 0, std::max(0, int(ui.fonts.size()) - 1));
    return h;
  }
  if (ui.menu_tool != ShotTool::None && ui.menu_open >= 0.999f && in(ui.menu)) {
    const auto rows = menu_rows(ui.menu_tool);
    h.kind = UiHit::MenuBody;
    for (size_t r = 0; r < rows.size() && r < ui.row_rects.size(); ++r) {
      const RectI area = ui.row_rects[r];
      if (y < area.t || y >= area.b) continue;
      h.row = int(r);
      switch (rows[r].kind) {
        case RowKind::Chips: {
          const auto rects = chip_rects(ui, ui.menu_tool, int(r), area, rows[r].chips);
          for (size_t i = 0; i < rects.size(); ++i)
            if (in(rects[i])) {
              h.kind = UiHit::Chip;
              h.index = int(i);
            }
          break;
        }
        case RowKind::Slider: {
          int x0, x1;
          slider_span(ui, area, x0, x1);
          if (x >= x0 - S(ui.scale, 6) && x <= x1 + S(ui.scale, 6)) {
            h.kind = UiHit::Slider;
            const float t = std::clamp(float(x - x0) / float(std::max(1, x1 - x0)), 0.0f, 1.0f);
            h.value = rows[r].lo + (rows[r].hi - rows[r].lo) * t;
          }
          break;
        }
        case RowKind::Swatches:
          for (int i = 0; i <= kSwatchCount; ++i)
            if (in(swatch_rect(ui, area, i))) {
              h.kind = i == kSwatchCount ? UiHit::CustomColour : UiHit::Swatch;
              h.index = i;
            }
          break;
        case RowKind::Font:
          if (x >= area.l && x < area.r) h.kind = UiHit::Font;
          break;
      }
      return h;
    }
    return h;
  }
  for (int i = 0; i < kBtnCount; ++i)
    if (in(ui.buttons[size_t(i)])) {
      h.kind = UiHit::Button;
      h.index = i;
      return h;
    }
  (void)s;
  return h;
}

void open_font_list(ShotUi& ui, const std::wstring& current) {
  ui.fonts_open = true;
  const int w = S(ui.scale, 260), h = kFontRows * font_row_h(ui) + S(ui.scale, 8);
  // Beside the menu, on whichever side has room; level with the menu's top, kept on the screen.
  int left = ui.menu.r + S(ui.scale, 6);
  if (left + w > ui.screen.r - 4) left = ui.menu.l - S(ui.scale, 6) - w;
  left = std::clamp(left, ui.screen.l + 4, std::max(ui.screen.l + 4, ui.screen.r - 4 - w));
  const int top = std::clamp(ui.menu.t, ui.screen.t + 4, std::max(ui.screen.t + 4, ui.screen.b - 4 - h));
  ui.font_list = {left, top, left + w, top + h};
  if (rects_meet(ui.font_list, ui.keep_clear)) {
    // Live drawing: off the REC bar. The menu's other side, else above or below the bar, on either side.
    const RectI k = ui.keep_clear;
    const int g = S(ui.scale, 6);
    const int other = left >= ui.menu.r ? ui.menu.l - g - w : ui.menu.r + g;
    auto at = [&](int l, int t) { return RectI{l, t, l + w, t + h}; };
    ui.font_list = first_clear({ui.font_list, at(other, top), at(left, k.t - g - h), at(other, k.t - g - h),
                                at(left, k.b + g), at(other, k.b + g)},
                               {k, ui.bar, ui.menu}, ui.screen);
  }
  const auto it = std::find(ui.fonts.begin(), ui.fonts.end(), current);
  const int idx = it == ui.fonts.end() ? 0 : int(it - ui.fonts.begin());
  ui.font_top = 0;
  scroll_font_list(ui, idx - kFontRows / 2);
}

float slider_value_at(const ShotUi& ui, int row, int x) {
  const auto rows = menu_rows(ui.menu_tool);
  if (row < 0 || row >= int(rows.size()) || row >= int(ui.row_rects.size())) return 0;
  int x0, x1;
  slider_span(ui, ui.row_rects[size_t(row)], x0, x1);
  const float t = std::clamp(float(x - x0) / float(std::max(1, x1 - x0)), 0.0f, 1.0f);
  return rows[size_t(row)].lo + (rows[size_t(row)].hi - rows[size_t(row)].lo) * t;
}

void scroll_font_list(ShotUi& ui, int rows) {
  ui.font_top = std::clamp(ui.font_top + rows, 0, std::max(0, int(ui.fonts.size()) - kFontRows));
}

void paint_toolbar(Gfx& g, const ShotUi& ui, const Palette& pal, ShotTool active, bool can_undo, bool can_clear) {
  const Slots sl = slots(ui.live);
  const ScrollCells sc = scroll_cells(1.0f, bar_cells_w(ui.live), kBarH, true);
  std::vector<uint32_t> px = scroll_pixels(sc, pal, false);
  const Rgb dark = darkest(pal), light = lightest(pal);
  auto put = [&](int x, int y, Rgb c) {
    if (x >= 0 && y >= 0 && x < sc.w && y < sc.h) px[size_t(y) * size_t(sc.w) + size_t(x)] = bgra(c);
  };
  for (int i = 0; i < sl.n; ++i) {
    const Btn b = sl.b[i];
    const int x0 = slot_left(sl, i);
    const bool on = tool_of(b) != ShotTool::None && tool_of(b) == active;
    const bool hov = ui.hover_button == int(b) && !on;
    // Each button sits on a plain plate, so its icon reads clearly on the parchment: dark with a light icon for
    // the chosen tool, the dither colour where the pointer is.
    for (int y = kSlotTop; y < kSlotBottom; ++y)
      for (int x = x0; x < x0 + kBtnW; ++x) {
        if (on) put(x, y, dark);
        else if (hov) put(x, y, pal.dither);
        else if (y > kSlotTop && y < kSlotBottom - 1 && x > x0 && x < x0 + kBtnW - 1) put(x, y, light);
      }
    const bool disabled = (b == Btn::Undo && !can_undo) || (b == Btn::Clear && !can_clear);
    const Rgb ink = on ? light : disabled ? pal.dither : dark;
    const int ix = x0 + (kBtnW - kIconW) / 2, iy = kSlotTop + (kSlotBottom - kSlotTop - kIconH) / 2;
    for (int y = 0; y < kIconH; ++y)
      for (int x = 0; x < kIconW; ++x)
        if (kIcons[int(b)][y][x] == '#') put(ix + x, iy + y, ink);
    // A short dithered line after each button but the last; a full-height one between tools and actions.
    if (i + 1 < sl.n) {
      const bool group = i == sl.group;
      const int lx = x0 + kBtnW + (kSep + (group ? kGroupExtra : 0)) / 2;
      const int top = group ? kSlotTop : kSlotTop + 3, bot = group ? kSlotBottom : kSlotBottom - 3;
      for (int y = top; y < bot; ++y)
        if (dither_is_light(lx, y, group ? 0.75f : 0.55f)) put(lx, y, dark);
    }
  }
  g.pixels(290, sc.w, sc.h, px, float(ui.bar.l), float(ui.bar.t), float(ui.cell));
}

void paint_menu(Gfx& g, const ShotUi& ui, const Palette& pal, const ShotSettings& s) {
  if (ui.menu_tool == ShotTool::None || ui.menu.w() <= 0) return;
  const int cols = ui.menu.w() / ui.cell, rows_c = ui.menu.h() / ui.cell;
  const ScrollCells sc = scroll_cells(ui.menu_open, cols, rows_c - 1, true);
  g.pixels(400, sc.w, sc.h, scroll_pixels(sc, pal, false), float(ui.menu.l), float(ui.menu.t), float(ui.cell));
  if (ui.menu_open < 0.999f) return;  // contents appear once it has unrolled
  const Rgb dark = darkest(pal), light = lightest(pal);
  const auto rows = menu_rows(ui.menu_tool);
  const TextStyle lab = label_style(ui.scale), chip = chip_style(ui.scale);
  const int cw = scroll_curl_width(rows_c - 1, true);
  for (size_t r = 0; r < rows.size() && r < ui.row_rects.size(); ++r) {
    const RectI area = ui.row_rects[r];
    // A plain plate behind each row keeps its label and controls clear of the parchment's grain.
    g.fill({ui.menu.l + (cw + 2) * ui.cell, area.t + 1, ui.menu.r - (cw + 2) * ui.cell, area.b - 1}, light);
    g.text(rows[r].label, {ui.menu.l + (cw + 3) * ui.cell, area.t, area.l, area.b}, dark, lab);
    switch (rows[r].kind) {
      case RowKind::Chips: {
        const auto rects = chip_rects(ui, ui.menu_tool, int(r), area, rows[r].chips);
        const auto labels = chip_labels(ui.menu_tool, int(r));
        const int value = chip_value(s, ui.menu_tool, int(r));
        const bool toggles = ui.menu_tool == ShotTool::Text;
        for (size_t i = 0; i < rects.size(); ++i) {
          const bool sel = toggles ? (value & (1 << i)) != 0 : value == int(i);
          const bool hov = ui.hover.kind == UiHit::Chip && ui.hover.row == int(r) && ui.hover.index == int(i);
          const RectI c = rects[i];
          g.fill(c, sel ? dark : hov ? pal.dither : light);
          g.frame(c, dark, std::max(1, ui.cell / 2));
          const Rgb ink = sel ? light : dark;
          if (!labels.empty()) {
            g.text(labels[i], c, ink, chip);
          } else if (const char* const* icon = chip_icon(ui.menu_tool, int(r), int(i))) {
            const int u = std::max(1, int(std::lround(2.0f * ui.scale)));
            const int ix = c.l + (c.w() - 9 * u) / 2, iy = c.t + (c.h() - 7 * u) / 2;
            for (int y = 0; y < 7; ++y)
              for (int x = 0; x < 9; ++x)
                if (icon[y][x] == '#') g.fill({ix + x * u, iy + y * u, ix + (x + 1) * u, iy + (y + 1) * u}, ink);
          }
        }
        break;
      }
      case RowKind::Slider: {
        int x0, x1;
        slider_span(ui, area, x0, x1);
        const float v = slider_value(s, ui.menu_tool, int(r));
        const float t = std::clamp((v - rows[r].lo) / (rows[r].hi - rows[r].lo), 0.0f, 1.0f);
        const int cy = (area.t + area.b) / 2, th = std::max(2, ui.cell);
        g.fill({x0, cy - th / 4, x1, cy - th / 4 + std::max(1, th / 2)}, pal.dither);
        g.fill({x0, cy - th / 2, x0 + int(t * float(x1 - x0)), cy - th / 2 + th}, dark);
        const int kx = x0 + int(t * float(x1 - x0)), kw = S(ui.scale, 8), kh = S(ui.scale, 14);
        g.fill({kx - kw / 2, cy - kh / 2, kx + kw / 2, cy + kh / 2}, dark);
        g.fill({kx - kw / 2 + 2, cy - kh / 2 + 2, kx + kw / 2 - 2, cy + kh / 2 - 2}, light);
        const std::wstring text = rows[r].percent ? std::to_wstring(int(std::lround(v * 100))) + L"%"
                                                  : std::to_wstring(int(std::lround(v))) + L" PX";
        g.text(text, {x1 + S(ui.scale, 8), area.t, area.r, area.b}, dark, lab);
        break;
      }
      case RowKind::Swatches: {
        const Rgb cur = colour_value(s, ui.menu_tool);
        bool matched = false;
        for (int i = 0; i < kSwatchCount; ++i) {
          const RectI c = swatch_rect(ui, area, i);
          const bool sel = swatch(i) == cur;
          matched = matched || sel;
          if (sel) g.frame({c.l - 3, c.t - 3, c.r + 3, c.b + 3}, dark, 2);
          g.fill(c, swatch(i));
          g.frame(c, dark, 1);
        }
        const RectI c = swatch_rect(ui, area, kSwatchCount);
        if (!matched) {
          g.frame({c.l - 3, c.t - 3, c.r + 3, c.b + 3}, dark, 2);
          g.fill(c, cur);
        }
        g.frame(c, dark, 1);
        TextStyle plus = chip;
        plus.size_px = 13.0f * ui.scale;
        g.text(L"+", c, matched ? dark : light, plus);
        break;
      }
      case RowKind::Font: {
        const RectI c{area.l, area.t + S(ui.scale, 3), area.r - S(ui.scale, 6), area.b - S(ui.scale, 3)};
        g.frame(c, dark, std::max(1, ui.cell / 2));
        if (IDWriteTextFormat* f = font_format(s.text.font, 13.0f * ui.scale)) {
          ComPtr<ID2D1SolidColorBrush> brush;
          g.target()->CreateSolidColorBrush(D2D1::ColorF(dark.r / 255.0f, dark.g / 255.0f, dark.b / 255.0f), &brush);
          const RectI t{c.l + S(ui.scale, 6), c.t, c.r - S(ui.scale, 20), c.b};
          g.target()->DrawText(s.text.font.c_str(), UINT32(s.text.font.size()), f,
                               D2D1::RectF(float(t.l), float(t.t), float(t.r), float(t.b)), brush.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        // A small pixel triangle: down when the list is closed, up when it is open.
        const int u = std::max(1, int(std::lround(ui.scale))), tx = c.r - S(ui.scale, 14), ty = (c.t + c.b) / 2;
        for (int i = 0; i < 4; ++i) {
          const int row = ui.fonts_open ? ty + 2 * u - i * u : ty - 2 * u + i * u;
          g.fill({tx - (3 - i) * u, row, tx + (4 - i) * u, row + u}, dark);
        }
        break;
      }
    }
  }

  // The font list, over the screenshot beside the menu: each name in its own font.
  if (ui.fonts_open) {
    const RectI fl = ui.font_list;
    g.fill(fl, light);
    g.frame(fl, dark, std::max(2, ui.cell));
    const int rh = font_row_h(ui);
    ComPtr<ID2D1SolidColorBrush> ink, inv;
    g.target()->CreateSolidColorBrush(D2D1::ColorF(dark.r / 255.0f, dark.g / 255.0f, dark.b / 255.0f), &ink);
    g.target()->CreateSolidColorBrush(D2D1::ColorF(light.r / 255.0f, light.g / 255.0f, light.b / 255.0f), &inv);
    for (int i = 0; i < kFontRows; ++i) {
      const int idx = ui.font_top + i;
      if (idx >= int(ui.fonts.size())) break;
      const RectI row{fl.l + S(ui.scale, 4), fl.t + S(ui.scale, 4) + i * rh, fl.r - S(ui.scale, 4),
                      fl.t + S(ui.scale, 4) + (i + 1) * rh};
      const bool sel = ui.fonts[size_t(idx)] == s.text.font;
      const bool hov = ui.hover.kind == UiHit::FontRow && ui.hover.index == idx;
      if (sel) g.fill(row, dark);
      else if (hov) g.dither_cover(row, pal.dither, 0.6f, 1);
      const std::wstring& name = ui.fonts[size_t(idx)];
      const bool symbol = std::find(ui.symbol_fonts.begin(), ui.symbol_fonts.end(), name) != ui.symbol_fonts.end();
      if (IDWriteTextFormat* f = font_format(symbol ? std::wstring(L"Segoe UI") : name, 14.0f * ui.scale)) {
        g.target()->DrawText(name.c_str(), UINT32(name.size()), f,
                             D2D1::RectF(float(row.l + S(ui.scale, 6)), float(row.t), float(row.r), float(row.b)),
                             sel ? inv.Get() : ink.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
      }
    }
    // A scroll position mark on the right edge.
    if (int(ui.fonts.size()) > kFontRows) {
      const int track = fl.h() - S(ui.scale, 8);
      const int th = std::max(S(ui.scale, 12), track * kFontRows / int(ui.fonts.size()));
      const int ty = fl.t + S(ui.scale, 4) +
                     (track - th) * ui.font_top / std::max(1, int(ui.fonts.size()) - kFontRows);
      g.fill({fl.r - S(ui.scale, 6), ty, fl.r - S(ui.scale, 3), ty + th}, dark);
    }
  }
}

RectI place_tip(const ShotUi& ui, int w, int h, RectI anchor) {
  const int x =
      std::clamp((anchor.l + anchor.r) / 2 - w / 2, ui.screen.l + 4, std::max(ui.screen.l + 4, ui.screen.r - 4 - w));
  // Under the anchor, unless a menu has unrolled there (then above it), or there is no room.
  const bool menu = ui.menu_tool != ShotTool::None;
  const bool menu_below = menu && ui.menu.t >= ui.bar.t;
  int y = anchor.b + S(ui.scale, 6);
  if (menu_below || y + h > ui.screen.b - 4) y = std::min(anchor.t, ui.bar.t) - S(ui.scale, 6) - h;
  const RectI r{x, y, x + w, y + h};
  if (!rects_meet(r, ui.keep_clear)) return r;
  // Live drawing: off the REC bar, above or below the toolbar and its menu.
  const int g = S(ui.scale, 6);
  const int top = std::min(anchor.t, menu ? std::min(ui.bar.t, ui.menu.t) : ui.bar.t) - g - h;
  const int bottom = std::max(anchor.b, menu ? std::max(ui.bar.b, ui.menu.b) : ui.bar.b) + g;
  return first_clear({r, {x, top, x + w, top + h}, {x, bottom, x + w, bottom + h}}, {ui.keep_clear}, ui.screen);
}

void paint_tip(Gfx& g, const ShotUi& ui, const Palette& pal, const std::wstring& text, RectI anchor) {
  if (text.empty()) return;
  const TextStyle st{11.0f * ui.scale, true, TextStyle::Center};
  const Size t = g.measure(text, st);
  const RectI r = place_tip(ui, t.w + S(ui.scale, 16), S(ui.scale, 22), anchor);
  g.fill(r, pal.base);
  g.frame(r, pal.highlight, 1);
  g.text(text, r, pal.highlight, st);
}

}  // namespace javil
