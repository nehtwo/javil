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

}  // namespace javil
