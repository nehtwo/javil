// The recorder process (javil.exe --record <mode>): picker -> VideoSession (video, sound, webcam) -> border and
// control bar -> stop -> result to the tray, which shows the balloon once this process exits.
//
// One STA UI thread owns every window and pumps messages for the whole session: the picker's, the session UI's, the
// IPC window's, and the capture items' Closed events. The tray is optional: without it (not running, Hello refused,
// or gone mid-recording) the clip is still recorded and saved, and [ STOP ] or the source ending stops it.
#include <windows.h>
#include <objbase.h>

#include <cwchar>
#include <optional>
#include <string>
#include <vector>

#include "core/failure_log.h"
#include "core/format.h"
#include "core/ipc.h"
#include "core/session_logic.h"
#include "core/settings.h"
#include "media/camera.h"
#include "recorder/camera_window.h"
#include "recorder/recorder_main.h"
#include "recorder/session_ui.h"
#include "recorder/video_session.h"
#include "tray/game_watch.h"
#include "ui/sound_player.h"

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

// What WM_JAVIL_STOP and [ STOP ] set; the recorder's message window and the session loop read it. `ui` is the
// session's bar and live drawing from its creation until the recording finishes (WM_JAVIL_DRAW and WM_JAVIL_MARK go to it),
// `session` the recording itself for as long.
struct StopState {
  bool picking = false;
  bool requested = false;
  SessionUi* ui = nullptr;
  VideoSession* session = nullptr;
};
StopState g_stop;

LRESULT CALLBACK recorder_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_JAVIL_STOP) {
    g_stop.requested = true;
    if (g_stop.picking) cancel_picker();  // Stop while choosing: a cancel, silent like Esc
    // Text being typed goes into the recording, and a colour dialog open in live drawing closes, so the stack
    // unwinds to the session loop, which stops.
    if (g_stop.ui) g_stop.ui->finish_drawing();
    return 0;
  }
  if (msg == WM_JAVIL_DRAW) {  // the DRAW key: drawing on or off (only toggles; nothing is made or deleted here)
    if (g_stop.ui && !g_stop.requested) g_stop.ui->toggle_drawing();
    return 0;
  }
  if (msg == WM_JAVIL_MARK) {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (g_stop.session && g_stop.ui && !g_stop.requested) {
      g_stop.session->add_moment(now.QuadPart);
      g_stop.ui->show_marked();
    }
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

// Keeps the PC awake and the display on while recording; release() (or the destructor) hands that back.
struct KeepAwake {
  bool held = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) != 0;
  void release() {
    if (held) SetThreadExecutionState(ES_CONTINUOUS);
    held = false;
  }
  ~KeepAwake() { release(); }
};

bool file_exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

uint64_t file_size(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA a{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
  return (uint64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

// Pumps messages until Stop ([ STOP ], WM_JAVIL_STOP) or the source ends (window closed, monitor lost, disk full,
// write failure). Never waits on the tray alone: the bar is always there when the tray is not. While `camera` runs it
// is polled, and stopped once it has failed (the video has dropped it), so its light goes off mid-recording too.
void wait_for_stop(const VideoSession& session, Camera* camera) {
  constexpr DWORD kCameraPollMs = 250;
  const HANDLE ended = session.ended_event();
  for (;;) {
    if (g_stop.requested || session.ended_by_source()) return;
    if (camera && FAILED(camera->status())) {
      camera->stop();
      camera = nullptr;
    }
    const DWORD r =
        MsgWaitForMultipleObjectsEx(1, &ended, camera ? kCameraPollMs : INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (r == WAIT_OBJECT_0) return;
    if (r == WAIT_TIMEOUT) continue;
    if (r != WAIT_OBJECT_0 + 1) return;  // WAIT_FAILED: stop and save rather than spin
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
}

int record(CaptureMode initial, int symbol, TrayLink& link) {
  const Settings settings = load_settings(settings_path());
  if (!media_foundation_present()) {  // before the picker: nothing could be recorded anyway
    log_failure(L"recording: Media Foundation is missing (N edition without the Media Feature Pack)");
    link.send_result(failed_result(MediaMissing, L""));
    return 6;
  }

  // The webcam opens while the user picks, so it is usually streaming by the time the recording starts. Declared
  // before the session, which reads it until it stops.
  Camera camera;
  if (settings.camera) camera.start(settings.camera_device, settings.camera_w, settings.camera_h);

  g_stop.picking = true;
  bool pick_failed = false;
  const std::optional<CaptureTarget> target = run_picker(initial, settings, symbol, pick_failed);
  g_stop.picking = false;
  if (!target || g_stop.requested) {  // Esc, the tray's Stop, or a picker that could not show
    link.send_result(pick_failed ? failed_result(0, L"") : cancelled_result());
    camera.stop();
    return pick_failed ? 2 : 0;
  }

  uint32_t warnings = 0;
  const SaveDirChoice dir = choose_save_dir(settings.save_dir, default_save_dir(), ensure_dir);
  if (!dir.usable) {  // neither the chosen folder nor Videos\javil can be written
    log_failure(L"recording: neither the save folder nor the default one can be written");
    link.send_result(failed_result(SaveFailed, L""));
    return 7;
  }
  if (dir.fell_back) warnings |= SaveDirFallback;
  SYSTEMTIME now{};
  GetLocalTime(&now);
  // A game's clips go in a folder of their own: the picked window's game, or the one under the middle of the area.
  const GameRules rules = build_game_rules(settings);
  const RectI& area = target->rect;
  const std::wstring game = target->mode == CaptureMode::Window
                                ? game_of_process(rules, target->pid)
                                : game_at_point(rules, {area.l + area.w() / 2, area.t + area.h() / 2});
  bool new_folder = false;
  const std::wstring clips = clip_dir(dir.dir, game_folder_name(game), ensure_dir, &new_folder);
  const std::wstring path = unique_clip_path(clips, now, file_exists);
  const auto drop_empty_folder = [&] {  // nothing was saved: the game folder goes, if it is new and empty
    if (new_folder) RemoveDirectoryW(clips.c_str());
  };

  // Before the bar, which hands it the live drawing marks (and is destroyed before it).
  VideoSession session;
  SessionUi ui;
  ui.create(*target, settings.theme, [] { g_stop.requested = true; },
            {settings.drawing, settings_path(),
             [&session](std::shared_ptr<const MarksSnapshot> m) { session.set_marks(std::move(m)); },
             [&session] { return session.enable_marks(); }});
  if (!ui.has_bar() && !link.tray) {  // nothing could stop the recording: do not start it
    OutputDebugStringW(L"javil: no control bar and no tray, not recording\n");
    log_failure(L"recording: the control bar could not be shown and no tray is running");
    drop_empty_folder();
    return 3;
  }
  // The webcam on screen, over the rectangle it is drawn into in the video.
  CameraWindow cam_window;
  if (settings.camera && settings.camera_on_screen) cam_window.create(*target, settings, camera);

  KeepAwake awake;  // no sleep and no display time-out while recording
  int rc = 0;
  bool finished = false, ending = false;
  // Sound, then video, then the MP4 is finalized, and the result goes to the tray. Runs once: on the normal path, or
  // inside WM_ENDSESSION when Windows signs out or shuts down mid-recording.
  const auto finish = [&] {
    if (finished) return;
    finished = true;
    g_stop.ui = nullptr;
    g_stop.session = nullptr;
    ui.finish_drawing();  // text being typed and the last marks go into the video before it stops
    cam_window.destroy();
    ui.destroy();
    session.stop();
    awake.release();
    warnings |= session.warnings();
    if (!session.saved()) {
      log_failure(L"recording: nothing was saved, " + failure_detail(0, warnings));
      drop_empty_folder();
      link.send_result(failed_result(warnings, path));
      rc = 5;
      return;
    }
    // The result first, so the tray never waits on the stop sound; the tray shows the balloon when this process exits.
    link.send_result(saved_result(path, warnings, session.duration_ms(), file_size(path), session.choice()));
  };
  EndSessionWindow end_session([&] {
                                 g_stop.requested = true;
                                 ending = true;  // no stop sound while Windows signs out or shuts down
                               },
                               [&] {
                                 g_stop.requested = true;  // so wait_for_stop returns once this has run
                                 ending = true;
                                 finish();
                               });

  // The start sound plays to its end before the capture and the audio start, so it is never in the recording (even
  // with ALL SYSTEM SOUNDS). 0: off.
  if (settings.sound_record_start > 0) {
    play_sound_sync(Sound::RecordStart, settings.sound_record_start);
    Sleep(40);  // and a short pause: the tail of the sound is out of the speakers before the capture opens
  }
  LARGE_INTEGER qpc_start{};
  QueryPerformanceCounter(&qpc_start);
  const HRESULT hr = session.start(*target, settings, path, qpc_start.QuadPart, settings.camera ? &camera : nullptr);
  if (FAILED(hr)) {  // no file exists (start deletes a partial one); session.warnings() names the cause it knows
    wchar_t msg[96];
    swprintf_s(msg, L"javil: recording failed to start, hr=0x%08lX\n", static_cast<unsigned long>(hr));
    OutputDebugStringW(msg);
    log_failure(L"recording: could not start, " + failure_detail(hr, warnings | session.warnings()));
    drop_empty_folder();
    finished = true;
    cam_window.destroy();
    ui.destroy();
    link.send_result(failed_result(warnings | session.warnings(), L""));
    return 4;
  }
  g_stop.session = &session;
  g_stop.ui = &ui;  // WM_JAVIL_DRAW, WM_JAVIL_MARK and WM_JAVIL_STOP reach the bar from now until finish()
  link.send(kCopyRecordingStarted, nullptr, 0);
  // Not when the video went without the camera (it could not be drawn there), or the window would show what the clip
  // lacks; a camera failing later hides it.
  if (!(session.warnings() & (CameraFailed | CameraBlocked))) cam_window.show();
  ui.show(qpc_start.QuadPart);

  wait_for_stop(session, settings.camera ? &camera : nullptr);
  finish();
  camera.stop();  // light off before the stop sound
  end_session.done();
  // Only after the file is finalized (and the result sent), so it can never be in the recording.
  if (rc == 0 && !ending) play_sound_sync(Sound::RecordStop, settings.sound_record_stop);
  return rc;
}

}  // namespace

constexpr wchar_t kEndSessionClass[] = L"javil.recorder.endsession";

EndSessionWindow::EndSessionWindow(std::function<void()> on_query, std::function<void()> on_end)
    : on_query_(std::move(on_query)), on_end_(std::move(on_end)) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kEndSessionClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
  // Top-level and never shown: WM_QUERYENDSESSION and WM_ENDSESSION go to every top-level window.
  hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, kEndSessionClass, L"javil", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                          wc.hInstance, this);
}

EndSessionWindow::~EndSessionWindow() {
  release_block();
  if (hwnd_) DestroyWindow(hwnd_);
}

void EndSessionWindow::done() {
  done_ = true;
  release_block();
}

void EndSessionWindow::release_block() {
  if (blocked_ && hwnd_) ShutdownBlockReasonDestroy(hwnd_);
  blocked_ = false;
}

LRESULT CALLBACK EndSessionWindow::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE)
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
  auto* self = reinterpret_cast<EndSessionWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (!self) return DefWindowProcW(h, msg, wp, lp);
  switch (msg) {
    case WM_QUERYENDSESSION:
      if (!self->done_) {
        // Shown on the "these apps are preventing shutdown" screen while the file is finalized.
        if (!self->blocked_) self->blocked_ = ShutdownBlockReasonCreate(h, L"Saving recording") != FALSE;
        if (self->on_query_) self->on_query_();
      }
      return TRUE;
    case WM_ENDSESSION:
      if (wp && !self->done_ && !self->in_end_) {
        self->in_end_ = true;  // the stop below can pump messages; never re-enter it
        if (self->on_end_) self->on_end_();
        self->in_end_ = false;
        self->done_ = true;
      }
      if (self->done_ || !wp) self->release_block();  // a cancelled shutdown: the recording still stops and saves
      return 0;
    case WM_NCDESTROY:
      self->hwnd_ = nullptr;
      break;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

bool media_foundation_present() {
  for (const wchar_t* dll : {L"mfplat.dll", L"mfreadwrite.dll"}) {
    HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    FreeLibrary(m);
  }
  return true;
}

int run_recorder(CaptureMode initial, int symbol) {
  // Tells the screenshot and GIF process to keep their sounds out of this recording (see kRecorderMutexName).
  const HANDLE running = CreateMutexW(nullptr, FALSE, kRecorderMutexName);
  // An STA, as winrt::init_apartment(single_threaded) would make; WGC delivers frames on its own threads.
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  int rc;
  {
    TrayLink link = connect_tray();
    rc = record(initial, symbol, link);
    if (link.self) DestroyWindow(link.self);
  }
  CoUninitialize();
  if (running) CloseHandle(running);
  return rc;
}

}  // namespace javil
