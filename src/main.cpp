#include <windows.h>

#include <cstdlib>
#include <cwchar>

#include "core/os.h"

namespace javil {
namespace {

// Stubs: replaced by the tray, settings and recorder entry points in later tasks.
int run_tray() { return 0; }
int run_settings() { return 0; }
int run_recorder(const wchar_t* /*mode*/) { return 0; }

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
  if (argc >= 2 && std::wcscmp(argv[1], L"--settings") == 0) return run_settings();
  if (argc >= 3 && std::wcscmp(argv[1], L"--record") == 0) return run_recorder(argv[2]);
  return run_tray();
}

}  // namespace
}  // namespace javil

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  return javil::run(__argc, __wargv);
}
