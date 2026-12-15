#pragma once
// QRush-style widgets: paint and hit-test only. They own no timers and no windows; the settings window
// routes input, owns state changes and drives redraws. Coordinates are physical px, `scale` is the DPI scale.
#include <cstdint>
#include <string>
#include <vector>

#include "core/hotkey.h"
#include "core/picker_logic.h"
#include "core/widgets_logic.h"
#include "ui/gfx.h"

namespace javil {

// Windows animation effects (SPI_GETCLIENTAREAANIMATION); true when the setting can't be read. Every blink and
// caret in javil's UI holds still when this is false.
bool animations_on();

// The system cursor for a pointer shape over a selection.
HCURSOR load_pick_cursor(PickCursor c);

struct Widget {
  RectI rect{0, 0, 0, 0};
  bool hover = false, focus = false;

  virtual ~Widget() = default;
  virtual void paint(Gfx& g, const Palette& pal, float scale) = 0;
  bool contains(int x, int y) const { return x >= rect.l && x < rect.r && y >= rect.t && y < rect.b; }
  bool inverted() const { return hover || focus; }

 protected:
  // 2px highlight outline, offset 2px outside rect (design px, multiplied by scale).
  void paint_focus(Gfx& g, const Palette& pal, float scale) const;
};

struct Button : Widget {
  std::wstring label;
  bool primary = false;
  bool pressed = false;
  void paint(Gfx& g, const Palette& pal, float scale) override;
};

struct Checkbox : Widget {
  std::wstring label;
  bool checked = false;
  void paint(Gfx& g, const Palette& pal, float scale) override;
};

struct Radio : Widget {
  std::wstring label;
  bool selected = false;
  void paint(Gfx& g, const Palette& pal, float scale) override;
};

struct KeyBox : Widget {
  Hotkey hotkey{};
  KeyBoxState state{};
  std::wstring error;      // shown on a line under the box
  bool in_use = false;     // another app holds this combination: drawn on `dither`, like a refused key
  uint64_t listen_ms = 0;  // ms since listening started; the owning window updates it from its own timer

  // 1 Hz caret; steady when Windows animation effects are off.
  bool caret_visible(uint64_t ms_since_listen) const;
  void paint(Gfx& g, const Palette& pal, float scale) override;
};

struct Slider : Widget {
  int min_value = 0, max_value = 100, step = 10;  // the volume slider's range; BITRATE sets 5..100 in 5s
  int value = 0;  // min_value..max_value, a multiple of `step` from min_value
  // Value for a pointer at physical x.
  int value_at(int x, float scale) const;
  void paint(Gfx& g, const Palette& pal, float scale) override;
};

struct ListPopup : Widget {
  std::vector<std::wstring> rows;
  int selected = 0;    // the current choice (-1: none)
  int hover_row = -1;  // under the pointer or keyboard; while set, it is the inverted row instead of `selected`
  std::wstring note;   // optional last row in `dither`, never selectable (e.g. an empty-list message)
  int top = 0;         // the first row drawn: a list taller than its rect scrolls
  int row_height(float scale) const;
  // Row index under the point, or -1 (the note row is never hit).
  int hit_test(int x, int y, float scale) const;
  void paint(Gfx& g, const Palette& pal, float scale) override;
};

}  // namespace javil
