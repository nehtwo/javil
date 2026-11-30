#include <windows.h>

#include <dwmapi.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <string_view>

#include "recorder/recorder_main.h"

using Microsoft::WRL::ComPtr;

namespace javil {

namespace {

BOOL CALLBACK add_monitor(HMONITOR mon, HDC, LPRECT, LPARAM lp) {
  auto& out = *reinterpret_cast<std::vector<MonitorInfo>*>(lp);
  MONITORINFOEXW mi{};
  mi.cbSize = sizeof mi;
  if (!GetMonitorInfoW(mon, &mi)) return TRUE;
  DEVMODEW dm{};
  dm.dmSize = sizeof dm;
  int hz = 60;
  if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
    hz = int(dm.dmDisplayFrequency);  // 0 and 1 mean "hardware default"
  const RECT& r = mi.rcMonitor;
  out.push_back({{r.left, r.top, r.right, r.bottom}, reinterpret_cast<uintptr_t>(mon), hz, false});
  return TRUE;
}

void mark_hdr(std::vector<MonitorInfo>& mons) {
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
  ComPtr<IDXGIAdapter1> adapter;
  for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
    ComPtr<IDXGIOutput> output;
    for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; ++o) {
      ComPtr<IDXGIOutput6> out6;
      DXGI_OUTPUT_DESC1 desc{};
      if (FAILED(output.As(&out6)) || FAILED(out6->GetDesc1(&desc))) continue;
      for (auto& m : mons)
        if (m.id == reinterpret_cast<uintptr_t>(desc.Monitor))
          m.hdr = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    }
  }
}

struct WindowScan {
  HWND exclude_owner;
  HWND shell;
  DWORD self_pid;
  std::vector<WindowInfo> out;
};

bool is_javil_class(HWND hwnd) {
  wchar_t cls[64] = {};
  GetClassNameW(hwnd, cls, 64);
  return std::wstring_view(cls).starts_with(L"javil.");
}

bool is_desktop_class(HWND hwnd) {
  wchar_t cls[16] = {};
  GetClassNameW(hwnd, cls, 16);
  const std::wstring_view c(cls);
  return c == L"Progman" || c == L"WorkerW";
}

BOOL CALLBACK add_window(HWND hwnd, LPARAM lp) {
  auto& scan = *reinterpret_cast<WindowScan*>(lp);
  if (hwnd == scan.shell || is_desktop_class(hwnd)) return TRUE;
  WindowInfo w{};
  w.hwnd = reinterpret_cast<uintptr_t>(hwnd);
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  w.pid = pid;
  // Click-through windows (WS_EX_TRANSPARENT) are overlays nobody can point at; treat them as not visible.
  w.visible = IsWindowVisible(hwnd) && !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT);
  w.own = pid == scan.self_pid || hwnd == scan.exclude_owner ||
          (scan.exclude_owner && GetAncestor(hwnd, GA_ROOTOWNER) == scan.exclude_owner) || is_javil_class(hwnd);
  if (w.visible) {  // the rest only matters for windows that can be picked
    DWORD cloaked = 0;
    w.cloaked = SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked != 0;
    w.minimized = IsIconic(hwnd) != FALSE;
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(hwnd, &r);
    w.bounds = {r.left, r.top, r.right, r.bottom};
    wchar_t title[256] = {};
    const int n = GetWindowTextW(hwnd, title, 256);
    w.title.assign(title, size_t(n > 0 ? n : 0));
  }
  scan.out.push_back(std::move(w));
  return TRUE;
}

}  // namespace

std::vector<MonitorInfo> enumerate_monitors(bool query_hdr) {
  std::vector<MonitorInfo> mons;
  EnumDisplayMonitors(nullptr, nullptr, add_monitor, reinterpret_cast<LPARAM>(&mons));
  if (query_hdr) mark_hdr(mons);
  return mons;
}

std::vector<WindowInfo> enumerate_windows(HWND exclude_owner) {
  WindowScan scan{exclude_owner, GetShellWindow(), GetCurrentProcessId(), {}};
  EnumWindows(add_window, reinterpret_cast<LPARAM>(&scan));  // top of the z-order first
  return std::move(scan.out);
}

}  // namespace javil
