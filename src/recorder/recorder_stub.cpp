#include "recorder/recorder_stub.h"

#include <windows.h>

#include <cstdint>
#include <cwchar>

#include "core/ipc.h"

namespace javil {

namespace {

LRESULT CALLBACK stub_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_JAVIL_STOP) {
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void send_copy(HWND tray, HWND self, ULONG_PTR kind, const void* data, DWORD size) {
  COPYDATASTRUCT cd{kind, size, const_cast<void*>(data)};
  SendMessageW(tray, WM_COPYDATA, reinterpret_cast<WPARAM>(self), reinterpret_cast<LPARAM>(&cd));
}

}  // namespace

int run_recorder_stub(const wchar_t* /*mode*/) {
  HWND tray = FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr);
  if (!tray) return 1;

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = stub_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kRecorderClass;
  if (!RegisterClassExW(&wc)) return 1;
  HWND self = CreateWindowExW(0, kRecorderClass, L"javil", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
  if (!self) return 1;

  uint64_t hello = reinterpret_cast<uintptr_t>(self);
  send_copy(tray, self, kCopyRecorderHello, &hello, sizeof hello);
  send_copy(tray, self, kCopyRecordingStarted, nullptr, 0);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);

  RecordResultMsg r{};
  r.ok = 1;
  r.duration_ms = 3000;
  wchar_t temp[MAX_PATH];
  DWORD n = GetTempPathW(MAX_PATH, temp);
  if (n > 0 && n < MAX_PATH) swprintf_s(r.path, L"%sjavil_stub.mp4", temp);
  send_copy(tray, self, kCopyResult, &r, sizeof r);
  DestroyWindow(self);
  return 0;
}

}  // namespace javil
