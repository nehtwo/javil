#include <windows.h>
#include <objbase.h>

#include <cstdlib>
#include <cwchar>
#include <string>

#include "core/os.h"
#include "core/picker_logic.h"
#include "core/settings.h"
#include "recorder/recorder_main.h"
#include "recorder/recorder_stub.h"
#include "settings_app/settings_window.h"
#include "tray/tray_app.h"
#include "ui/render_test.h"

namespace javil {
namespace {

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

const wchar_t* arg_value(int argc, wchar_t** argv, const wchar_t* name) {
  for (int i = 1; i + 1 < argc; ++i)
    if (std::wcscmp(argv[i], name) == 0) return argv[i + 1];
  return nullptr;
}

// --render-settings <png> --theme <key> --scale <f>
int run_render_settings(int argc, wchar_t** argv) {
  const wchar_t* png = arg_value(argc, argv, L"--render-settings");
  const wchar_t* theme_arg = arg_value(argc, argv, L"--theme");
  const wchar_t* scale_arg = arg_value(argc, argv, L"--scale");
  if (!png || !theme_arg || !scale_arg) return 2;
  const auto theme = theme_from_key(theme_arg);
  const float scale = std::wcstof(scale_arg, nullptr);
  if (!theme || !(scale >= 0.5f && scale <= 8.0f)) return 2;
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const bool ok = render_settings_png(png, *theme, scale);
  CoUninitialize();
  return ok ? 0 : 3;
}

// Writes one UTF-8 line to `path`, or to the parent's console when path is null.
bool write_line(const wchar_t* path, const std::wstring& line) {
  if (!path) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return false;
    HANDLE out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    const bool ok = WriteConsoleW(out, line.c_str(), DWORD(line.size()), &n, nullptr) != FALSE;
    CloseHandle(out);
    return ok;
  }
  const int len = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), nullptr, 0, nullptr, nullptr);
  std::string utf8(size_t(len > 0 ? len : 0), '\0');
  WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), utf8.data(), len, nullptr, nullptr);
  HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  const bool ok = WriteFile(f, utf8.data(), DWORD(utf8.size()), &n, nullptr) != FALSE;
  CloseHandle(f);
  return ok;
}

// Debug entry: --pick <region|desktop|window|screen> [--out <file>] [--capturable]. Runs the picker and prints the
// CaptureTarget (or CANCELLED) as one line. --capturable leaves the overlay visible to screen capture.
int run_pick(int argc, wchar_t** argv) {
  const auto mode = argc >= 3 ? mode_from_key(argv[2]) : std::nullopt;
  if (!mode) return 1;
  picker_debug_allow_capture(has_arg(argc, argv, L"--capturable"));
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const std::optional<CaptureTarget> target = run_picker(*mode, load_settings(settings_path()));
  CoUninitialize();
  return write_line(arg_value(argc, argv, L"--out"), (target ? format_target(*target) : L"CANCELLED") + L"\r\n")
             ? 0
             : 3;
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
  if (std::wcscmp(argv[1], L"--render-settings") == 0) return run_render_settings(argc, argv);
  if (std::wcscmp(argv[1], L"--settings") == 0) return run_settings();
  if (std::wcscmp(argv[1], L"--pick") == 0) return run_pick(argc, argv);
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
