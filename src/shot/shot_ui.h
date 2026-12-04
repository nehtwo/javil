#pragma once
// The screenshot editor's toolbar (a row of small parchment scrolls) and the option menu that unrolls under it for
// the chosen tool: layout, painting and hit testing.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "core/shot_model.h"
#include "core/theme.h"
#include "ui/gfx.h"

namespace javil {

// Clear is live drawing's only: the editors never show it (its rect stays empty), and live drawing shows Draw to
// Undo and Clear, without the output buttons.
enum class Btn { Draw, Marker, Text, Shape, Eraser, Undo, Save, Copy, Print, Google, Share, Close, Clear, Count };
constexpr int kBtnCount = int(Btn::Count);

ShotTool tool_of(Btn b);  // ShotTool::None for the action buttons
// "DRAW", "SAVE  CTRL+S", "CLEAR ALL", ...; in the GIF editor the actions say what they do with the GIF
// ("SAVE GIF  CTRL+S").
std::wstring button_tip(Btn b, bool gif = false);

// The swatches every colour row offers (a custom colour is a 13th choice).
constexpr int kSwatchCount = 12;
Rgb swatch(int i);

// One row of an option menu.
enum class RowKind { Chips, Slider, Swatches, Font };
struct MenuRow {
  RowKind kind;
  std::wstring label;
  int chips = 0;  // Chips: how many
  float lo = 0, hi = 1;  // Slider range
  bool percent = false;  // Slider shown as a percentage
};
std::vector<MenuRow> menu_rows(ShotTool tool);
// The chosen chip in a row, a slider's value, the colour of a Swatches row.
int chip_value(const ShotSettings& s, ShotTool tool, int row);
void set_chip(ShotSettings& s, ShotTool tool, int row, int chip);
float slider_value(const ShotSettings& s, ShotTool tool, int row);
void set_slider(ShotSettings& s, ShotTool tool, int row, float v);
Rgb colour_value(const ShotSettings& s, ShotTool tool);
void set_colour(ShotSettings& s, ShotTool tool, Rgb c);

// What the pointer is over in the toolbar or menu.
struct UiHit {
  enum Kind { None, Button, Chip, Slider, Swatch, CustomColour, Font, MenuBody, FontRow } kind = None;
  int index = 0;  // button, chip, swatch or font row
  int row = 0;    // the menu row
  float value = 0;  // Slider: the value at the pointer
};

struct ShotUi {
  bool live = false;  // live drawing's toolbar (set before layout_toolbar): the tools, Undo and Clear
  RectI keep_clear{};  // live drawing: the REC bar; the menu, font list and tooltips open off it
  float scale = 1.0f;
  int cell = 2;  // the scrolls' pixel size
  RectI screen{};  // the monitor area the toolbar and menu stay on
  RectI bar{};
  std::array<RectI, kBtnCount> buttons{};  // empty for the buttons this toolbar doesn't show
  ShotTool menu_tool = ShotTool::None;  // the menu shown (its tool)
  float menu_open = 0.0f;               // 0..1 unrolled
  RectI menu{};
  std::vector<RectI> row_rects;  // each row's control area
  // The font list (Text tool): open, its rect, the first row shown and the fonts.
  bool fonts_open = false;
  RectI font_list{};
  int font_top = 0;
  std::vector<std::wstring> fonts;
  std::vector<std::wstring> symbol_fonts;  // listed in Segoe UI: their own glyphs aren't letters
  // Hover and press feedback.
  int hover_button = -1;
  UiHit hover;
  // The GIF editor's timeline, a second scroll as wide as the toolbar (laid out by layout_toolbar when gif is set):
  // play/pause, the frame strip with its trim handles, the time, and the LOW / HIGH chips.
  bool gif = false;
  RectI gif_bar{}, gif_play{}, gif_strip{}, gif_time{}, gif_low{}, gif_high{};
};

// What the GIF timeline shows.
struct GifBarState {
  int count = 0, cur = 0, first = 0, last = 0;  // frames; the trim keeps first..last
  bool playing = false;
  GifQuality quality = GifQuality::High;
};
enum class GifHit { None, Play, Strip, First, Last, Low, High, Body };
GifHit hit_gif_bar(const ShotUi& ui, const GifBarState& st, int x, int y);
// The frame under x on the strip (clamped to 0..count-1).
int gif_strip_frame(const ShotUi& ui, int count, int x);
void paint_gif_bar(Gfx& g, const ShotUi& ui, const Palette& pal, const GifBarState& st, GifHit hover);
std::wstring gif_tip(GifHit h);

// Toolbar size for a scale (the live toolbar is shorter), and laying it out for a selection.
Size toolbar_size(float scale, bool live = false);
void layout_toolbar(ShotUi& ui, RectI selection, RectI screen, float scale);
// Lays out the menu for `tool` under (or above) the toolbar; ShotTool::None closes it.
void layout_menu(ShotUi& ui, ShotTool tool);

UiHit hit_ui(const ShotUi& ui, const ShotSettings& s, int x, int y);
// Opens the font list beside the menu, scrolled to show the current font; and scrolls it by `rows`.
void open_font_list(ShotUi& ui, const std::wstring& current);
void scroll_font_list(ShotUi& ui, int rows);
// A menu slider row's value for a pointer at x (for dragging the knob outside the row).
float slider_value_at(const ShotUi& ui, int row, int x);

// `active` is the selected tool; `can_undo` greys Undo, `can_clear` Clear.
void paint_toolbar(Gfx& g, const ShotUi& ui, const Palette& pal, ShotTool active, bool can_undo,
                   bool can_clear = true);
void paint_menu(Gfx& g, const ShotUi& ui, const Palette& pal, const ShotSettings& s);
// Where a w x h tooltip for `anchor` goes: under it, or above the toolbar when a menu has unrolled below or there
// is no room; off keep_clear, above or below the toolbar and its menu.
RectI place_tip(const ShotUi& ui, int w, int h, RectI anchor);
// A small plate with a line of text near `anchor` (tooltips, "SAVED").
void paint_tip(Gfx& g, const ShotUi& ui, const Palette& pal, const std::wstring& text, RectI anchor);

}  // namespace javil
