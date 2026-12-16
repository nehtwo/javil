#pragma once
#include <windows.h>

#include "core/resolution.h"

namespace javil {

// Window capture records a window's client area: the caption and the resize border are left out. All screen px
// (javil is per-monitor DPI aware, so every call below is physical px, whatever the window's own awareness).

// The window's DWMWA_EXTENDED_FRAME_BOUNDS (GetWindowRect if DWM refuses); false when the window is gone.
bool window_frame_bounds(HWND hwnd, RectI& out);
// The box to copy out of a capture frame of the window (frame px; `content` of it is valid): the client area, or the
// whole content when it cannot be told.
RectI window_crop(HWND hwnd, Size content);
// What window capture records now, on the screen: the client area, or the frame bounds when the client cannot be
// told. Empty ({}) when the window is gone or minimised.
RectI captured_window_rect(HWND hwnd);

}  // namespace javil
