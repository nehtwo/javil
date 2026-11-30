#include <windows.h>
#include <objbase.h>

#include <cstdlib>
#include <cwchar>

#include "core/os.h"
#include "recorder/recorder_stub.h"
#include "tray/tray_app.h"
#include "ui/render_test.h"

namespace javil {
namespace {

// Stub: replaced by the settings window in a later task.
int run_settings() { return 0; }

bool is_recorder_mode(const wchar_t* m) {
  for (const wchar_t* ok : {L"region", L"desktop", L"window", L"screen"}) {
    if (std::wcscmp(m, ok) == 0) return true;
  }
  return false;
}

bool has_arg(int argc, wchar_t** argv, const wchar_t* arg) {
  for (int i = 1; i < argc; ++i) {
    if (std::wcscmp(argv[i], arg) == 0) return true;
  }
  return false;
}

bool read_os_version(unsigned& major, unsigned& build) {
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (!ntdll) return false;
  auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
  if (!fn) return false;
  OSVERSIONINFOW vi{};
  vi.dwOSVersionInfoSize = sizeof vi;
  if (fn(&vi) != 0) return false;
  major = vi.dwMajorVersion;
  build = vi.dwBuildNumber;
  return true;
}

int run(int argc, wchar_t** argv) {
  unsigned major = 0, build = 0;
  if (!read_os_version(major, build) || !is_supported_build(major, build)) {
    MessageBoxW(nullptr, L"JAVIL NEEDS WINDOWS 11. THIS IS NOT WINDOWS 11.", L"javil", MB_OK | MB_ICONERROR);
    return 1;
  }
  if (argc < 2) return run_tray();
  if (std::wcscmp(argv[1], L"--render-test") == 0) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const int rc = run_render_test(argc, argv);
    CoUninitialize();
    return rc;
  }
  if (std::wcscmp(argv[1], L"--settings") == 0) return run_settings();
  if (std::wcscmp(argv[1], L"--record") == 0) {
    // A bare --record, an unknown mode or --target (not handled by the stub) never falls through to the tray.
    if (argc < 3 || !is_recorder_mode(argv[2]) || has_arg(argc, argv, L"--target")) return 1;
    return run_recorder_stub(argv[2]);
  }
  return 1;  // unknown arguments
}

}  // namespace
}  // namespace javil

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  return javil::run(__argc, __wargv);
}
