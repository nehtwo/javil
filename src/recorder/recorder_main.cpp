// The recorder process (javil.exe --record <mode>): picker -> VideoSession (video and sound) -> border and
// control bar -> stop -> optional save chime -> result to the tray, which shows the balloon once this process exits.
//
// One STA UI thread owns every window and pumps messages for the whole session: the picker's, the session UI's, the
// IPC window's, and the capture items' Closed events. The tray is optional: without it (not running, Hello refused,
// or gone mid-recording) the clip is still recorded and saved, and [ STOP ] or the source ending stops it.
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>

#include <cwchar>
#include <optional>
#include <string>
#include <vector>

#include "core/chime.h"
#include "core/format.h"
#include "core/ipc.h"
#include "core/session_logic.h"
#include "core/settings.h"
#include "recorder/recorder_main.h"
#include "recorder/session_ui.h"
#include "recorder/video_session.h"

namespace javil {

namespace {

constexpr UINT kSendTimeoutMs = 2000;

// The tray's message window, while it answers. Every send that fails (the tray is gone or hung) drops it.
struct TrayLink {
  HWND tray = nullptr;
  HWND self = nullptr;

  bool send(ULONG_PTR kind, const void* data, DWORD size) {
    if (!tray || !self) return false;
    COPYDATASTRUCT cd{kind, size, const_cast<void*>(data)};
    DWORD_PTR reply = 0;
    if (!SendMessageTimeoutW(tray, WM_COPYDATA, reinterpret_cast<WPARAM>(self), reinterpret_cast<LPARAM>(&cd),
                             SMTO_ABORTIFHUNG, kSendTimeoutMs, &reply)) {
      tray = nullptr;
      return false;
    }
    return reply != 0;
  }
  void send_result(const RecordResultMsg& r) { send(kCopyResult, &r, sizeof r); }
};

// What WM_JAVIL_STOP and [ STOP ] set; the recorder's message window and the session loop read it.
struct StopState {
  bool picking = false;
  bool requested = false;
};
StopState g_stop;

LRESULT CALLBACK recorder_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_JAVIL_STOP) {
    g_stop.requested = true;
    if (g_stop.picking) cancel_picker();  // Stop while choosing: a cancel, silent like Esc
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// The message-only window the tray posts WM_JAVIL_STOP to; nullptr if it cannot be made (then no tray link).
HWND create_ipc_window() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = recorder_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kRecorderClass;
  if (!RegisterClassExW(&wc)) return nullptr;
  return CreateWindowExW(0, kRecorderClass, L"javil", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
}

TrayLink connect_tray() {
  TrayLink link;
  link.self = create_ipc_window();
  link.tray = FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr);
  const uint64_t hello = reinterpret_cast<uintptr_t>(link.self);
  // FALSE: this tray did not start us (e.g. scripts/overlay-latency.ps1 runs the recorder directly).
  if (!link.send(kCopyRecorderHello, &hello, sizeof hello)) link.tray = nullptr;
  return link;
}

bool file_exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

uint64_t file_size(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA a{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
  return (uint64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

// Only after the file is finalized (and the result sent), so it can never be in the recording. winmm.dll is
// delay-loaded: this is the only thing that loads it, and only in the recorder.
void play_chime(int volume) {
  if (volume <= 0) return;
  const std::vector<uint8_t> wav = make_wav(synth_chime(48000, float(volume) / 100.0f), 48000);
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
}

// Pumps messages until Stop ([ STOP ], WM_JAVIL_STOP) or the source ends (window closed, monitor lost, disk full,
// write failure). Never waits on the tray alone: the bar is always there when the tray is not.
void wait_for_stop(const VideoSession& session) {
  const HANDLE ended = session.ended_event();
  for (;;) {
    if (g_stop.requested || session.ended_by_source()) return;
    const DWORD r = MsgWaitForMultipleObjectsEx(1, &ended, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (r == WAIT_OBJECT_0) return;
    if (r != WAIT_OBJECT_0 + 1) return;  // WAIT_FAILED: stop and save rather than spin
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
}

int record(CaptureMode initial, TrayLink& link) {
  const Settings settings = load_settings(settings_path());
  if (!media_foundation_present()) {  // before the picker: nothing could be recorded anyway
    link.send_result(failed_result(MediaMissing, L""));
    return 6;
  }

  g_stop.picking = true;
  bool pick_failed = false;
  const std::optional<CaptureTarget> target = run_picker(initial, settings, pick_failed);
  g_stop.picking = false;
  if (!target || g_stop.requested) {  // Esc, the tray's Stop, or a picker that could not show
    link.send_result(pick_failed ? failed_result(0, L"") : cancelled_result());
    return pick_failed ? 2 : 0;
  }

  uint32_t warnings = 0;
  const SaveDirChoice dir = choose_save_dir(settings.save_dir, default_save_dir(), ensure_dir);
  if (!dir.usable) {  // neither the chosen folder nor Videos\javil can be written
    link.send_result(failed_result(SaveFailed, L""));
    return 7;
  }
  if (dir.fell_back) warnings |= SaveDirFallback;
  SYSTEMTIME now{};
  GetLocalTime(&now);
  const std::wstring path = unique_clip_path(dir.dir, now, file_exists);

  SessionUi ui;
  ui.create(*target, settings.theme, [] { g_stop.requested = true; });
  if (!ui.has_bar() && !link.tray) {  // nothing could stop the recording: do not start it
    OutputDebugStringW(L"javil: no control bar and no tray, not recording\n");
    return 3;
  }

  VideoSession session;
  LARGE_INTEGER qpc_start{};
  QueryPerformanceCounter(&qpc_start);
  const HRESULT hr = session.start(*target, settings, path, qpc_start.QuadPart);
  if (FAILED(hr)) {  // no file exists (start deletes a partial one); session.warnings() names the cause it knows
    wchar_t msg[96];
    swprintf_s(msg, L"javil: recording failed to start, hr=0x%08lX\n", static_cast<unsigned long>(hr));
    OutputDebugStringW(msg);
    ui.destroy();
    link.send_result(failed_result(warnings | session.warnings(), L""));
    return 4;
  }
  link.send(kCopyRecordingStarted, nullptr, 0);
  ui.show(qpc_start.QuadPart);

  wait_for_stop(session);
  ui.destroy();
  session.stop();  // sound, then video, then the MP4 is finalized
  warnings |= session.warnings();
  if (!session.saved()) {
    link.send_result(failed_result(warnings, path));
    return 5;
  }
  // The result first, so the tray never waits on the chime; the tray shows the balloon when this process exits.
  link.send_result(saved_result(path, warnings, session.duration_ms(), file_size(path), session.choice()));
  if (settings.chime) play_chime(settings.chime_volume);
  return 0;
}

}  // namespace

bool media_foundation_present() {
  for (const wchar_t* dll : {L"mfplat.dll", L"mfreadwrite.dll"}) {
    HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    FreeLibrary(m);
  }
  return true;
}

int run_recorder(CaptureMode initial) {
  // An STA, as winrt::init_apartment(single_threaded) would make; WGC delivers frames on its own threads.
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  int rc;
  {
    TrayLink link = connect_tray();
    rc = record(initial, link);
    if (link.self) DestroyWindow(link.self);
  }
  CoUninitialize();
  return rc;
}

}  // namespace javil
