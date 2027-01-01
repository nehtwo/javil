#include "ui/window_sight.h"

#include <dwmapi.h>

#include <utility>
#include <vector>

#include "core/cover.h"

namespace javil {
namespace {

// Windows above this one that hide what is under them. A see-through or oddly shaped one may not.
BOOL CALLBACK add_window_above(HWND w, LPARAM p) {
  auto& [me, rects] = *reinterpret_cast<std::pair<HWND, std::vector<RectI>>*>(p);
  if (w == me) return FALSE;
  DWORD cloaked = 0;
  RECT r{};
  if (IsWindowVisible(w) && !IsIconic(w) && !(GetWindowLongPtrW(w, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) &&
      GetWindowRgnBox(w, &r) == ERROR && SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) &&
      !cloaked && SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))
    rects.push_back({r.left, r.top, r.right, r.bottom});
  return TRUE;
}

}  // namespace

bool behind_windows(HWND hwnd, RectI r) {
  POINT at{};
  ClientToScreen(hwnd, &at);
  std::pair<HWND, std::vector<RectI>> above{hwnd, {}};
  EnumWindows(add_window_above, reinterpret_cast<LPARAM>(&above));
  return fully_covered({r.l + at.x, r.t + at.y, r.r + at.x, r.b + at.y}, above.second);
}

}  // namespace javil
