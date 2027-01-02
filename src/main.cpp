#include <windows.h>
#include <dwmapi.h>
#include <objbase.h>

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cwchar>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "clips/export_main.h"
#include "core/format.h"
#include "core/gabriel.h"
#include "core/intro_logic.h"
#include "core/os.h"
#include "core/picker_logic.h"
#include "core/replay_logic.h"
#include "core/session_files.h"
#include "core/settings.h"
#include "core/symbols.h"
#include "core/video_logic.h"
#include "recorder/recorder_main.h"
#include "recorder/video_session.h"
#include "replay/replay_main.h"
#include "replay/session_writer.h"
#include "settings_app/intro_window.h"
#include "settings_app/settings_window.h"
#include "shot/shot_window.h"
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

// --cross <n>: the symbol the tray picked for this run (core/symbols.h); -1 without one.
int symbol_arg(int argc, wchar_t** argv) {
  const wchar_t* s = arg_value(argc, argv, L"--cross");
  return s ? parse_symbol(s) : -1;
}

// --render-settings <png> --theme <key> --scale <f> [--page capture|replay|clips|screenshots] [--open [--large <w>x<h>]] [--focus <n>] [--popup <n>] [--sample [--sessions]] [--themes] [--ms <n>]
int run_render_settings(int argc, wchar_t** argv) {
  const wchar_t* png = arg_value(argc, argv, L"--render-settings");
  const wchar_t* theme_arg = arg_value(argc, argv, L"--theme");
  const wchar_t* scale_arg = arg_value(argc, argv, L"--scale");
  if (!png || !theme_arg || !scale_arg) return 2;
  const auto theme = theme_from_key(theme_arg);
  const float scale = std::wcstof(scale_arg, nullptr);
  if (!theme || !(scale >= 0.5f && scale <= 8.0f)) return 2;
  const wchar_t* page = arg_value(argc, argv, L"--page");
  const wchar_t* const kPages[] = {L"capture", L"replay", L"clips", L"screenshots"};
  int shown = 0;
  while (page && shown < 4 && std::wcscmp(page, kPages[shown]) != 0) ++shown;
  if (shown == 4) return 2;
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const wchar_t* focus = arg_value(argc, argv, L"--focus");
  const wchar_t* popup = arg_value(argc, argv, L"--popup");
  const wchar_t* ms = arg_value(argc, argv, L"--ms");  // how long the picture has been moving
  Size large{};
  if (const wchar_t* s = arg_value(argc, argv, L"--large")) swscanf_s(s, L"%dx%d", &large.w, &large.h);
  const wchar_t* fools = arg_value(argc, argv, L"--fools");  // open, and laughing for so many ms
  const bool ok = render_settings_png(png, *theme, scale, std::max(0, symbol_arg(argc, argv)), shown, focus ? _wtoi(focus) : -1,
                                      popup ? std::clamp(_wtoi(popup), 0, 10) : 0, has_arg(argc, argv, L"--sample"),
                                      has_arg(argc, argv, L"--themes"), has_arg(argc, argv, L"--open"), ms ? _wtoi(ms) / 1000.0 : 0.0,
                                      fools ? std::max(0, _wtoi(fools)) : -1, large, has_arg(argc, argv, L"--sessions"));
  CoUninitialize();
  return ok ? 0 : 3;
}

// Writes one UTF-8 line to `path`; when path is null, to redirected stdout or else the parent's console.
// --scene <arch|press|light|altarpiece|spoken|manuscript|dust>: which picture the intro shows.
std::optional<IntroScene> scene_arg(int argc, wchar_t** argv) {
  const wchar_t* s = arg_value(argc, argv, L"--scene");
  return s ? parse_intro_scene(s) : std::nullopt;
}

// --settings [--line <n>] [--cross <n>] [--intro [--scene <...>]]
int run_settings_args(int argc, wchar_t** argv) {
  const wchar_t* line = arg_value(argc, argv, L"--line");
  return run_settings(has_arg(argc, argv, L"--intro"), line ? parse_header_line(line) : -1,
                      scene_arg(argc, argv), symbol_arg(argc, argv));
}

// --render-intro <file.png> --theme <key> --scale <f> --ms <n> [--hover <0..1>] [--zoom-ms <n>] [--quote <i>]
// [--scene <...> [--press <0..1>]] [--work <w>x<h>]
int run_render_intro(int argc, wchar_t** argv) {
  const wchar_t* png = arg_value(argc, argv, L"--render-intro");
  const wchar_t* theme_arg = arg_value(argc, argv, L"--theme");
  const wchar_t* scale_arg = arg_value(argc, argv, L"--scale");
  const wchar_t* ms_arg = arg_value(argc, argv, L"--ms");
  if (!png || !theme_arg || !scale_arg || !ms_arg) return 2;
  const auto theme = theme_from_key(theme_arg);
  const float scale = std::wcstof(scale_arg, nullptr);
  if (!theme || !(scale >= 0.5f && scale <= 8.0f)) return 2;
  const wchar_t* hover = arg_value(argc, argv, L"--hover");
  const wchar_t* zoom = arg_value(argc, argv, L"--zoom-ms");
  const wchar_t* quote = arg_value(argc, argv, L"--quote");
  const wchar_t* press = arg_value(argc, argv, L"--press");
  Size work{};
  if (const wchar_t* s = arg_value(argc, argv, L"--work")) swscanf_s(s, L"%dx%d", &work.w, &work.h);
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const bool ok = render_intro_png(png, *theme, scale, std::wcstoll(ms_arg, nullptr, 10),
                                   hover ? std::wcstof(hover, nullptr) : 0.0f,
                                   zoom ? std::wcstoll(zoom, nullptr, 10) : -1, quote ? _wtoi(quote) : 0,
                                   scene_arg(argc, argv).value_or(IntroScene::Arch),
                                   press ? std::wcstof(press, nullptr) : 0.0f, work);
  CoUninitialize();
  return ok ? 0 : 3;
}

// --render-shot <file.png> --theme <key> --scale <f> [--tool <draw|marker|text|shape|eraser|fonts|pick>]
// --render-gif <file.png> ... the same, for the GIF editor. `pick`: the picker with an area settled.
int run_render_shot(int argc, wchar_t** argv) {
  const bool gif = arg_value(argc, argv, L"--render-gif") != nullptr;
  const wchar_t* png = arg_value(argc, argv, gif ? L"--render-gif" : L"--render-shot");
  const wchar_t* theme_arg = arg_value(argc, argv, L"--theme");
  const wchar_t* scale_arg = arg_value(argc, argv, L"--scale");
  if (!png || !theme_arg || !scale_arg) return 2;
  const auto theme = theme_from_key(theme_arg);
  const float scale = std::wcstof(scale_arg, nullptr);
  if (!theme || !(scale >= 0.5f && scale <= 4.0f)) return 2;
  const wchar_t* tool = arg_value(argc, argv, L"--tool");
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const bool ok = render_shot_png(png, *theme, scale, symbol_arg(argc, argv), tool ? tool : L"", gif);
  CoUninitialize();
  return ok ? 0 : 3;
}

bool write_line(const wchar_t* path, const std::wstring& line);
std::wstring full_path(const wchar_t* arg);
std::wstring settings_ini(int argc, wchar_t** argv);

// Headless GIF recording (testing and diagnostics): --record-gif <out.gif> --target rect:<l>,<t>,<r>,<b>
// --seconds <n> [--low] [--settings <ini>]. Prints `saved=<path> frames=<n> written=<n> out=<W>x<H> fps=<n> ...` and exits 0, or
// `failed...` and exits 3.
int run_record_gif(int argc, wchar_t** argv) {
  const wchar_t* out = arg_value(argc, argv, L"--record-gif");
  const wchar_t* spec_arg = arg_value(argc, argv, L"--target");
  const wchar_t* seconds_arg = arg_value(argc, argv, L"--seconds");
  if (!out || !spec_arg || !seconds_arg) return 1;
  const auto spec = parse_target_spec(spec_arg);
  const double seconds = std::wcstod(seconds_arg, nullptr);
  if (!spec || spec->kind != TargetSpec::Kind::Rect || !(seconds > 0 && seconds <= 60)) return 1;
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const std::wstring line = record_gif_file(out, spec->rect, seconds,
                                            has_arg(argc, argv, L"--low") ? GifQuality::Low : GifQuality::High,
                                            settings_ini(argc, argv));
  CoUninitialize();
  write_line(nullptr, line + L"\n");
  return line.rfind(L"saved=", 0) == 0 ? 0 : 3;
}

bool write_line(const wchar_t* path, const std::wstring& line) {
  const int len = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), nullptr, 0, nullptr, nullptr);
  std::string utf8(size_t(len > 0 ? len : 0), '\0');
  WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), utf8.data(), len, nullptr, nullptr);
  if (!path) {
    // Redirected output (a pipe or a file) gets UTF-8; otherwise the parent's console, if any.
    const HANDLE std_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (std_out && std_out != INVALID_HANDLE_VALUE &&
        (GetFileType(std_out) == FILE_TYPE_PIPE || GetFileType(std_out) == FILE_TYPE_DISK)) {
      DWORD n = 0;
      return WriteFile(std_out, utf8.data(), DWORD(utf8.size()), &n, nullptr) != FALSE;
    }
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return false;
    HANDLE out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    const bool ok = WriteConsoleW(out, line.c_str(), DWORD(line.size()), &n, nullptr) != FALSE;
    CloseHandle(out);
    return ok;
  }
  HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  const bool ok = WriteFile(f, utf8.data(), DWORD(utf8.size()), &n, nullptr) != FALSE;
  CloseHandle(f);
  return ok;
}

// Debug entry: --pick <region|desktop|window|screen> [--out <file>] [--capturable]. Runs the picker and prints the
// CaptureTarget (or CANCELLED, or FAILED when the overlay could not be shown) as one line. --capturable leaves the
// overlay visible to screen capture.
int run_pick(int argc, wchar_t** argv) {
  const auto mode = argc >= 3 ? mode_from_key(argv[2]) : std::nullopt;
  if (!mode) return 1;
  picker_debug_allow_capture(has_arg(argc, argv, L"--capturable"));
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  bool failed = false;
  const std::optional<CaptureTarget> target = run_picker(*mode, load_settings(settings_path()), symbol_arg(argc, argv), failed);
  CoUninitialize();
  const std::wstring line = target ? format_target(*target) : failed ? L"FAILED" : L"CANCELLED";
  return write_line(arg_value(argc, argv, L"--out"), line + L"\r\n") ? 0 : 3;
}

// What a --target spec points at, as the picker would have returned it.
std::optional<CaptureTarget> target_from_spec(CaptureMode mode, const TargetSpec& spec) {
  const std::vector<MonitorInfo> mons = enumerate_monitors(false);
  CaptureTarget t{mode, {0, 0, 0, 0}, 0, 0, {}};
  switch (spec.kind) {
    case TargetSpec::Kind::Monitor:
      if (mode == CaptureMode::Window || spec.monitor >= mons.size()) return std::nullopt;
      t.rect = mons[spec.monitor].bounds;
      t.monitors = {spec.monitor};
      return t;
    case TargetSpec::Kind::Rect:
      if (mode == CaptureMode::Window) return std::nullopt;
      t.rect = even_rect(spec.rect);
      t.monitors = monitors_touching(t.rect, mons);
      if (t.monitors.empty() || !(t.rect.w() >= 2 && t.rect.h() >= 2)) return std::nullopt;
      return t;
    case TargetSpec::Kind::Window: {
      const HWND hwnd = reinterpret_cast<HWND>(spec.hwnd);
      if (!IsWindow(hwnd)) return std::nullopt;
      RECT r{};
      if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(hwnd, &r);
      DWORD pid = 0;
      GetWindowThreadProcessId(hwnd, &pid);
      t.mode = CaptureMode::Window;
      t.rect = {r.left, r.top, r.right, r.bottom};
      t.hwnd = spec.hwnd;
      t.pid = pid;
      t.monitors = monitors_touching(t.rect, mons);
      return t;
    }
  }
  return std::nullopt;
}

// Headless recording (testing and diagnostics): --record <mode> --target <spec> --seconds <n> --out <file>
// [--fps <n>] [--res <original|2160|1440|1080|720|480>] [--quality <standard|high|max>] [--bitrate <mbps>]
// [--software] [--mic] [--system]
// [--app <exe>] [--app-pid <pid>] [--settings <ini>]. Settings come from settings.ini, or from the file given with
// --settings (read only; a missing or empty file means the defaults, which is how tests avoid the user's own sound
// settings); --fps, --res and --quality override them for this
// run only, --software sets the CPU encoder, and so do the audio flags: when any of --mic, --system, --app, --app-pid
// is given, exactly those sources are on (--app-pid stands in for the picked window's process). Prints
// `saved=<path> out=<W>x<H> fps=<n> warnings=<hex> audio=<0|1> encoder=<gpu|cpu>` to the parent's console and exits 0 once the file is saved. A start that fails prints `failed hr=<hex> warnings=<hex>` and
// exits 3; no Media Foundation (N editions) exits 5.
int run_record_headless(int argc, wchar_t** argv) {
  const auto mode = mode_from_key(argv[2]);
  const wchar_t* spec_arg = arg_value(argc, argv, L"--target");
  const wchar_t* seconds_arg = arg_value(argc, argv, L"--seconds");
  const wchar_t* out_arg = arg_value(argc, argv, L"--out");
  if (!mode || !spec_arg || !seconds_arg || !out_arg) return 1;
  const auto spec = parse_target_spec(spec_arg);
  const double seconds = std::wcstod(seconds_arg, nullptr);
  if (!spec || !(seconds > 0 && seconds <= 24 * 3600)) return 1;
  Settings settings = load_settings(settings_ini(argc, argv));
  if (const wchar_t* fps = arg_value(argc, argv, L"--fps")) {
    settings.fps = int(std::wcstol(fps, nullptr, 10));
    if (settings.fps < 1 || settings.fps > 240) return 1;
  }
  if (const wchar_t* res = arg_value(argc, argv, L"--res")) {
    const auto cap = resolution_from_key(res);
    if (!cap) return 1;
    settings.resolution = *cap;
  }
  if (const wchar_t* quality = arg_value(argc, argv, L"--quality")) {
    const auto mbps = bitrate_from_quality_key(quality);
    if (!mbps) return 1;
    settings.bitrate_mbps = *mbps;
  }
  if (const wchar_t* bitrate = arg_value(argc, argv, L"--bitrate")) {  // Mbps, snapped to 5..100 like the setting
    settings.bitrate_mbps = clamp_bitrate_mbps(int(std::wcstol(bitrate, nullptr, 10)));
  }
  const wchar_t* app_arg = arg_value(argc, argv, L"--app");
  const wchar_t* app_pid_arg = arg_value(argc, argv, L"--app-pid");
  if (has_arg(argc, argv, L"--mic") || has_arg(argc, argv, L"--system") || app_arg || app_pid_arg) {
    settings.mic = has_arg(argc, argv, L"--mic");
    settings.system_sound = has_arg(argc, argv, L"--system");
    settings.app_sound = app_arg || app_pid_arg;
    // --app may repeat, one program each (a full path gives its file name); an empty name, or only --app-pid, means
    // the recorded window's app.
    std::vector<std::wstring> apps;
    for (int i = 1; i + 1 < argc; ++i) {
      if (std::wcscmp(argv[i], L"--app") != 0) continue;
      std::wstring name = argv[i + 1];
      name.erase(0, name.find_last_of(L"\\/") == std::wstring::npos ? 0 : name.find_last_of(L"\\/") + 1);
      apps.push_back(name.empty() ? std::wstring(kRecordedWindowApp) : name);
    }
    settings.app_exes = clean_app_exes(apps);
    if (apps.size() > kMaxAppExes)
      std::fwprintf(stderr, L"javil: --app takes at most %zu different programs; only the first %zu are recorded\n",
                    kMaxAppExes, kMaxAppExes);
    if (settings.app_exes.empty()) {
      if (app_arg) {
        std::fwprintf(stderr, L"javil: --app needs a program's file name, like spotify.exe\n");
        return 1;
      }
      settings.app_exes = {kRecordedWindowApp};
    }
  }
  uint32_t app_pid = 0;
  if (app_pid_arg) {
    app_pid = uint32_t(std::wcstoul(app_pid_arg, nullptr, 10));
    if (app_pid == 0) return 1;
  }
  if (has_arg(argc, argv, L"--software")) settings.encoder = VideoEncoder::Cpu;
  if (!media_foundation_present()) return 5;
  wchar_t full[MAX_PATH * 4];
  const DWORD n = GetFullPathNameW(out_arg, DWORD(std::size(full)), full, nullptr);
  if (n == 0 || n >= std::size(full)) return 1;
  const std::wstring path(full, n);

  // An STA, as winrt::init_apartment(single_threaded) would make; WGC delivers frames on its own threads.
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  int rc = 3;
  {
    auto target = target_from_spec(*mode, *spec);
    if (target && app_pid_arg) target->pid = app_pid;
    VideoSession session;
    LARGE_INTEGER start{}, freq{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    const HRESULT started = target ? session.start(*target, settings, path, start.QuadPart) : E_INVALIDARG;
    if (target && FAILED(started)) {
      wchar_t line[96];
      swprintf_s(line, L"failed hr=0x%08lX warnings=0x%x\r\n", static_cast<unsigned long>(started),
                 unsigned(session.warnings()));
      write_line(nullptr, line);
    }
    if (SUCCEEDED(started)) {
      // A sign-out or shutdown stops and finalizes the file, as in the recorder.
      bool stop_requested = false;
      EndSessionWindow end_session([&] { stop_requested = true; }, [&] {
        stop_requested = true;
        session.stop();
      });
      const int64_t end = start.QuadPart + int64_t(seconds * double(freq.QuadPart));
      for (;;) {
        QueryPerformanceCounter(&now);
        if (now.QuadPart >= end || stop_requested) break;
        const DWORD ms = DWORD((end - now.QuadPart) * 1000 / freq.QuadPart) + 1;
        const HANDLE ended = session.ended_event();
        // Pump: the capture items' Closed events are delivered to this (STA) thread.
        const DWORD r = MsgWaitForMultipleObjects(1, &ended, FALSE, ms, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) break;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
      }
      session.stop();
      end_session.done();
      if (session.saved()) {
        const EncodeChoice c = session.choice();
        write_line(nullptr, format_record_result(path, c.out, c.fps, session.warnings(),
                                                  session.audio_track_count() > 0) +
                                L" encoder=" + (session.hardware_encoder() ? L"gpu" : L"cpu") + L"\r\n");
        rc = 0;
      } else {
        rc = 4;
      }
    }
  }
  CoUninitialize();
  return rc;
}

// The full path of `arg` (relative to the current folder), or empty.
std::wstring full_path(const wchar_t* arg) {
  wchar_t full[MAX_PATH * 4];
  const DWORD n = GetFullPathNameW(arg, DWORD(std::size(full)), full, nullptr);
  return n == 0 || n >= std::size(full) ? std::wstring() : std::wstring(full, n);
}

// The settings file of a headless run: the --settings argument, else the user's settings.ini.
std::wstring settings_ini(int argc, wchar_t** argv) {
  const wchar_t* p = arg_value(argc, argv, L"--settings");
  return p ? full_path(p) : settings_path();
}

// Headless instant replay (testing): --replay-test (--pid <pid> | --desktop [--monitor <i>] [--exclude-pid <pid>] |
// --auto [--game-at <s> --pid <pid>] [--desktop-at <s>] [--exclude-pid <pid>]) --minutes <n> --buffer <dir>
// --save-after <s> [--out <file>] [--settings <ini>] [--sessions-root <dir>: whole sessions too, in there]. Without --out (only with --settings) the clip goes where the
// tray's would: the ini's save folder, or its game's folder in there. --exclude-pid leaves that process's sounds (and its children's) out,
// as a tray-started desktop replay leaves out javil's own. --auto films the main monitor as --desktop, and after
// --game-at seconds films process <pid>'s window instead (as if the tray named that game), after --desktop-at seconds
// the main monitor again. Captures the process's window (--desktop: the main monitor, or monitor <i>, with system sound) into a buffer in <dir> (never the tray's), saves
// the last <n> minutes to <file> after <s> seconds and stops. Settings come from settings.ini or the --settings file
// (never written). Prints `saved=<path> ms=<n> bytes=<n>` and exits 0, or `failed state=<n> hr=<hex>` and exits 3.
int run_replay_headless(int argc, wchar_t** argv) {
  const wchar_t* pid_arg = arg_value(argc, argv, L"--pid");
  const wchar_t* minutes_arg = arg_value(argc, argv, L"--minutes");
  const wchar_t* buffer_arg = arg_value(argc, argv, L"--buffer");
  const wchar_t* save_arg = arg_value(argc, argv, L"--save-after");
  const wchar_t* out_arg = arg_value(argc, argv, L"--out");
  const wchar_t* monitor_arg = arg_value(argc, argv, L"--monitor");
  const wchar_t* exclude_arg = arg_value(argc, argv, L"--exclude-pid");
  const wchar_t* game_at_arg = arg_value(argc, argv, L"--game-at");
  const wchar_t* desktop_at_arg = arg_value(argc, argv, L"--desktop-at");
  ReplayTestFlags flags;
  flags.desktop = has_arg(argc, argv, L"--desktop");
  flags.autom = has_arg(argc, argv, L"--auto");
  flags.pid = pid_arg != nullptr;
  flags.monitor = monitor_arg != nullptr;
  flags.exclude_pid = exclude_arg != nullptr;
  flags.game_at = game_at_arg != nullptr;
  flags.desktop_at = desktop_at_arg != nullptr;
  if (!replay_test_flags_ok(flags) || !minutes_arg || !buffer_arg || !save_arg) return 1;
  if (!out_arg && !arg_value(argc, argv, L"--settings")) return 1;  // never the user's own folder by accident
  ReplayTestArgs a;
  a.mode = flags.autom ? ReplayMode::Auto : flags.desktop ? ReplayMode::Desktop : ReplayMode::Games;
  if (monitor_arg) {
    wchar_t* end = nullptr;
    const unsigned long m = std::wcstoul(monitor_arg, &end, 10);
    if (!end || end == monitor_arg || *end != 0) return 1;
    a.monitor = size_t(m);
  }
  if (exclude_arg) {
    wchar_t* end = nullptr;
    const unsigned long pid = std::wcstoul(exclude_arg, &end, 10);
    if (!end || end == exclude_arg || *end != 0 || pid == 0) return 1;
    a.exclude_pid = uint32_t(pid);
  }
  if (game_at_arg) {
    const std::optional<double> at = parse_replay_seconds(game_at_arg);
    if (!at) return 1;
    a.game_at = *at;
  }
  if (desktop_at_arg) {
    const std::optional<double> at = parse_replay_seconds(desktop_at_arg);
    if (!at) return 1;
    a.desktop_at = *at;
  }
  a.pid = pid_arg ? uint32_t(std::wcstoul(pid_arg, nullptr, 10)) : 0;
  a.minutes = int(std::wcstol(minutes_arg, nullptr, 10));
  a.save_after = std::wcstod(save_arg, nullptr);
  a.buffer = full_path(buffer_arg);
  if (out_arg) a.out = full_path(out_arg);
  if (const wchar_t* root = arg_value(argc, argv, L"--sessions-root")) {
    a.sessions_root = full_path(root);
    if (a.sessions_root.empty()) return 1;
  }
  a.settings = settings_ini(argc, argv);
  if ((pid_arg != nullptr) != (a.pid != 0) || a.minutes < 1 || a.minutes > 60 || !(a.save_after >= 0 && a.save_after <= 4 * 3600) ||
      a.buffer.empty() || (out_arg && a.out.empty()))
    return 1;
  int rc = 3;
  const std::wstring line = run_replay_test(a, rc);
  write_line(nullptr, line + L"\r\n");
  return rc;
}

// --export <clip> [--from <ms>] [--until <ms>] [--crop <l>,<t>,<r>,<b>] [--tracks <1 or 0>,...]
// [--size original|custom:<bytes>|share] [--quiet]: saves that part of a clip beside it as `<name> edit.mp4`. --tracks: the
// clip's sound tracks, the mix first. --quiet (last): no notification and no line in javil.log. Prints the result.
int run_export_args(int argc, wchar_t** argv) {
  const bool quiet = argc > 3 && std::wcscmp(argv[argc - 1], L"--quiet") == 0;
  auto r = parse_export(quiet ? argc - 1 : argc, argv);
  if (!r || (r->clip = full_path(r->clip.c_str())).empty()) return 1;
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 3;
  std::wstring line;
  const int rc = run_export(*r, quiet, line);
  CoUninitialize();
  write_line(nullptr, line + L"\r\n");
  return rc;
}

// --finish-sessions [<folder>]: finishes the sessions a crash left unfinished, in that Javil Sessions folder, or in the one
// of the save folder and the one of the default save folder. Exits 0 when none is left.
int run_finish_sessions(int argc, wchar_t** argv) {
  std::vector<std::wstring> roots;
  if (argc > 2) {
    roots.push_back(full_path(argv[2]));
    if (roots[0].empty()) return 1;
  } else {
    const std::wstring save_dir = load_settings(settings_path()).save_dir;
    roots.push_back(sessions_root(default_save_dir()));
    if (!save_dir.empty() && _wcsicmp(save_dir.c_str(), default_save_dir().c_str()) != 0) roots.push_back(sessions_root(save_dir));
  }
  return replay::finish_sessions(roots) == 0 ? 0 : 3;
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
    MessageBoxW(nullptr, L"JAVIL NEEDS WINDOWS 11 OR LATER.", L"javil", MB_OK | MB_ICONERROR);
    return 1;
  }
  if (argc < 2) return run_tray(false);
  if (std::wcscmp(argv[1], L"--render-test") == 0) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const int rc = run_render_test(argc, argv);
    CoUninitialize();
    return rc;
  }
  if (std::wcscmp(argv[1], L"--render-settings") == 0) return run_render_settings(argc, argv);
  if (std::wcscmp(argv[1], L"--render-intro") == 0) return run_render_intro(argc, argv);
  if (std::wcscmp(argv[1], L"--render-shot") == 0 || std::wcscmp(argv[1], L"--render-gif") == 0)
    return run_render_shot(argc, argv);
  if (std::wcscmp(argv[1], L"--shot") == 0) return run_shot(symbol_arg(argc, argv));
  if (std::wcscmp(argv[1], L"--gif") == 0) return run_gif(symbol_arg(argc, argv));
  if (std::wcscmp(argv[1], L"--record-gif") == 0) return run_record_gif(argc, argv);
  if (std::wcscmp(argv[1], L"--settings") == 0) return run_settings_args(argc, argv);
  if (std::wcscmp(argv[1], L"--autostart") == 0) return run_tray(true);
  if (std::wcscmp(argv[1], L"--export") == 0) return run_export_args(argc, argv);
  if (std::wcscmp(argv[1], L"--finish-sessions") == 0) return run_finish_sessions(argc, argv);
  if (std::wcscmp(argv[1], L"--pick") == 0) return run_pick(argc, argv);
  if (std::wcscmp(argv[1], L"--replay-test") == 0) return run_replay_headless(argc, argv);
  if (std::wcscmp(argv[1], L"--replay") == 0) {
    const auto arg = argc >= 3 ? parse_replay_arg(argv[2]) : std::nullopt;
    const wchar_t* none = arg_value(argc, argv, L"--no-session");
    return arg ? run_replay(arg->pid, arg->mode, none ? uint32_t(std::wcstoul(none, nullptr, 10)) : 0) : 1;
  }
  if (std::wcscmp(argv[1], L"--record") == 0) {
    // A bare --record or an unknown mode never falls through to the tray. With --target it records headless;
    // without it, it is the recorder the tray starts: picker, recording, result.
    if (argc < 3 || !is_recorder_mode(argv[2])) return 1;
    if (has_arg(argc, argv, L"--target")) return run_record_headless(argc, argv);
    return run_recorder(*mode_from_key(argv[2]), symbol_arg(argc, argv));
  }
  return 1;  // unknown arguments
}

}  // namespace
}  // namespace javil

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  // First: every later LoadLibrary (the delay-load helper's d3d11, dxgi, d2d1, mfplat, ... included) searches
  // System32 only, never the folder a portable javil.exe was dropped in (DLL planting). Static imports get the same
  // rule from /DEPENDENTLOADFLAG in CMakeLists.txt.
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
  return javil::run(__argc, __wargv);
}
