#pragma once
// What the screenshot editor starts from: the whole desktop frozen at the moment the hotkey was pressed, the
// windows on it (for click-to-select) and the monitors.
#include <windows.h>

#include <cstdint>
#include <vector>

#include "core/resolution.h"

namespace javil {

struct ScreenGrab {
  RectI virt{0, 0, 0, 0};       // the virtual desktop in screen coordinates
  std::vector<uint32_t> px;     // virt.w() x virt.h(), top-down BGRA, alpha 255
  std::vector<RectI> windows;   // visible top-level windows, front to back, in desktop pixels (virt.l/t = 0)
  std::vector<RectI> monitors;  // in desktop pixels
  std::vector<UINT> monitor_dpi;
};

// Grabs the desktop (BitBlt with CAPTUREBLT) and lists windows and monitors. Call before any window of ours shows.
bool grab_screen(ScreenGrab& out);

// The front-most listed window containing p, or the monitor containing p if none does.
RectI window_or_monitor_at(const ScreenGrab& g, int x, int y);
// The monitor (index) containing p, else the nearest.
int monitor_at(const ScreenGrab& g, int x, int y);

}  // namespace javil
