#include "recorder/window_rect.h"

#include <dwmapi.h>

#include "core/client_crop.h"

namespace javil {

namespace {

// The client area in screen px; empty when there is none (minimised, zero size).
RectI client_on_screen(HWND hwnd) {
  RECT c{};
  if (!GetClientRect(hwnd, &c)) return {};
  POINT tl{c.left, c.top}, br{c.right, c.bottom};
  if (!ClientToScreen(hwnd, &tl) || !ClientToScreen(hwnd, &br)) return {};
  return {tl.x, tl.y, br.x, br.y};
}

}  // namespace

bool window_frame_bounds(HWND hwnd, RectI& out) {
  if (!hwnd || !IsWindow(hwnd)) return false;
  RECT r{};
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) && !GetWindowRect(hwnd, &r))
    return false;
  out = {r.left, r.top, r.right, r.bottom};
  return true;
}

RectI window_crop(HWND hwnd, Size content) {
  RectI frame{};
  if (!window_frame_bounds(hwnd, frame) || IsIconic(hwnd)) return client_crop({0, 0, 0, 0}, {}, content);
  return client_crop(frame, client_on_screen(hwnd), content);
}

RectI captured_window_rect(HWND hwnd) {
  RectI frame{};
  if (!window_frame_bounds(hwnd, frame) || IsIconic(hwnd)) return {};
  return client_screen_rect(frame, client_crop(frame, client_on_screen(hwnd), {frame.w(), frame.h()}));
}

}  // namespace javil
