#include "shot/shot_capture.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>

namespace javil {
namespace {

struct EnumCtx {
  ScreenGrab* g;
};

BOOL CALLBACK on_window(HWND hwnd, LPARAM lp) {
  auto& g = *reinterpret_cast<EnumCtx*>(lp)->g;
  if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
  DWORD cloaked = 0;
  if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
  RECT r{};
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(hwnd, &r);
  if (r.right - r.left < 8 || r.bottom - r.top < 8) return TRUE;
  // The desktop itself (Progman / WorkerW) covers everything; a click there means "this monitor".
  wchar_t cls[32]{};
  GetClassNameW(hwnd, cls, 32);
  if (lstrcmpW(cls, L"Progman") == 0 || lstrcmpW(cls, L"WorkerW") == 0) return TRUE;
  g.windows.push_back({r.left - g.virt.l, r.top - g.virt.t, r.right - g.virt.l, r.bottom - g.virt.t});
  return TRUE;
}

BOOL CALLBACK on_monitor(HMONITOR mon, HDC, LPRECT r, LPARAM lp) {
  auto& g = *reinterpret_cast<ScreenGrab*>(lp);
  g.monitors.push_back({r->left - g.virt.l, r->top - g.virt.t, r->right - g.virt.l, r->bottom - g.virt.t});
  UINT dx = 96, dy = 96;
  if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
  g.monitor_dpi.push_back(dx);
  return TRUE;
}

bool inside(RectI r, int x, int y) { return x >= r.l && x < r.r && y >= r.t && y < r.b; }

}  // namespace

bool grab_screen(ScreenGrab& g) {
  g = {};
  g.virt.l = GetSystemMetrics(SM_XVIRTUALSCREEN);
  g.virt.t = GetSystemMetrics(SM_YVIRTUALSCREEN);
  g.virt.r = g.virt.l + GetSystemMetrics(SM_CXVIRTUALSCREEN);
  g.virt.b = g.virt.t + GetSystemMetrics(SM_CYVIRTUALSCREEN);
  const int w = g.virt.w(), h = g.virt.h();
  if (w <= 0 || h <= 0) return false;

  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  bool ok = false;
  if (dib && bits) {
    HGDIOBJ old = SelectObject(mem, dib);
    ok = BitBlt(mem, 0, 0, w, h, screen, g.virt.l, g.virt.t, SRCCOPY | CAPTUREBLT) != FALSE;
    GdiFlush();
    if (ok) {
      g.px.assign(static_cast<const uint32_t*>(bits), static_cast<const uint32_t*>(bits) + size_t(w) * size_t(h));
      for (uint32_t& p : g.px) p |= 0xFF000000u;  // BitBlt leaves alpha undefined
    }
    SelectObject(mem, old);
  }
  if (dib) DeleteObject(dib);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  if (!ok) return false;

  EnumCtx ctx{&g};
  EnumWindows(on_window, reinterpret_cast<LPARAM>(&ctx));
  EnumDisplayMonitors(nullptr, nullptr, on_monitor, reinterpret_cast<LPARAM>(&g));
  if (g.monitors.empty()) {
    g.monitors.push_back({0, 0, w, h});
    g.monitor_dpi.push_back(96);
  }
  return true;
}

int monitor_at(const ScreenGrab& g, int x, int y) {
  int best = 0;
  long long best_d = -1;
  for (size_t i = 0; i < g.monitors.size(); ++i) {
    const RectI& m = g.monitors[i];
    if (inside(m, x, y)) return int(i);
    const long long dx = x < m.l ? m.l - x : (x >= m.r ? x - m.r + 1 : 0);
    const long long dy = y < m.t ? m.t - y : (y >= m.b ? y - m.b + 1 : 0);
    const long long d = dx * dx + dy * dy;
    if (best_d < 0 || d < best_d) {
      best_d = d;
      best = int(i);
    }
  }
  return best;
}

RectI window_or_monitor_at(const ScreenGrab& g, int x, int y) {
  for (const RectI& w : g.windows)
    if (inside(w, x, y)) {
      // Kept to the desktop: a maximised window's frame reaches a few pixels past its monitor.
      return {std::max(w.l, 0), std::max(w.t, 0), std::min(w.r, g.virt.w()), std::min(w.b, g.virt.h())};
    }
  return g.monitors[size_t(monitor_at(g, x, y))];
}

}  // namespace javil
