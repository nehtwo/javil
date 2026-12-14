#include "tray/tray_app.h"

#include <imm.h>
#include <shellapi.h>
#include <windowsx.h>

#include <array>
#include <cstring>
#include <cwchar>
#include <optional>
#include <type_traits>
#include <vector>

#include "core/format.h"
#include "core/hotkey.h"
#include "core/hotkey_registry.h"
#include "core/ipc.h"
#include "core/settings.h"
#include "core/tray_logic.h"

namespace javil {

namespace {

constexpr UINT WM_TRAY_CALLBACK = WM_APP + 10;
constexpr UINT kIconId = 1;
// Hotkey ids are the HotkeyAction index + 1; the scratch id is only held inside a kCopyTryHotkey request.
constexpr int kStopHotkeyId = 1 + static_cast<int>(HotkeyAction::Stop);
constexpr int kDrawHotkeyId = 1 + static_cast<int>(HotkeyAction::Draw);
constexpr int kScratchHotkeyId = 0x100;
// The kTrayClass window is message-only, and message-only windows never get broadcasts such as TaskbarCreated,
// so a never-shown top-level window owns the notify icon and the menu.
constexpr wchar_t kShellClass[] = L"javil.tray.shell";

enum MenuId : UINT {
  kMenuCapture = 100,  // + HotkeyAction index, for the four capture actions, the screenshot and the GIF
  kMenuStop = 110,
  kMenuOpenFolder,
  kMenuSettings,
  kMenuQuit,
};

struct Tray {
  HINSTANCE inst = nullptr;
  HWND msg_wnd = nullptr;    // kTrayClass, message-only: hotkeys and IPC
  HWND shell_wnd = nullptr;  // kShellClass, hidden top-level: notify icon, menu, TaskbarCreated
  UINT taskbar_created = 0;
  Settings settings;
  TrayController ctl;
  HICON icon = nullptr;
  HANDLE recorder = nullptr;  // child process handles, waited on by the message loop
  HANDLE settings_proc = nullptr;
  HWND recorder_wnd = nullptr;  // from the recorder's Hello
  Hotkey draw_key{};  // the DRAW key this recording took (empty: none, or drawing off); a settings reload keeps it
  HeldHotkeys held{};  // what is registered under each action id (id = action index + 1)
  std::wstring balloon_path;  // file selected when the last balloon is clicked; empty after a failure
  bool icon_added = false;
  // Quit while a recorder runs: Stop was sent; the loop quits once the recorder exits or at quit_deadline.
  bool quitting = false;
  ULONGLONG quit_deadline = 0;
};

constexpr ULONGLONG kQuitWaitMs = 10000;

Tray* g_tray = nullptr;

std::wstring quoted(const std::wstring& s) { return L"\"" + s + L"\""; }

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }  // ASCII mode names only

// Starts `exe` with `args`. Returns the process handle (thread handle closed), or nullptr.
HANDLE start_process(const std::wstring& exe, const std::wstring& args) {
  std::wstring cmd = quoted(exe) + L" " + args;
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  // Suspended until it may take the foreground: the overlay or the settings window comes to the front from a
  // hotkey (the tray holds the foreground right while it handles the hotkey or the menu click).
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si,
                      &pi)) {
    return nullptr;
  }
  if (!AllowSetForegroundWindow(pi.dwProcessId))  // the tray had no foreground right to pass on
    OutputDebugStringW(L"javil: AllowSetForegroundWindow failed; the child may open behind other windows\n");
  const bool resumed = ResumeThread(pi.hThread) != DWORD(-1);
  CloseHandle(pi.hThread);
  if (!resumed) {  // never leave a suspended child behind
    TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    return nullptr;
  }
  return pi.hProcess;
}

void run_explorer(const std::wstring& args) {
  wchar_t win[MAX_PATH];
  UINT n = GetWindowsDirectoryW(win, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return;
  if (HANDLE h = start_process(std::wstring(win, n) + L"\\explorer.exe", args)) CloseHandle(h);
}

NOTIFYICONDATAW icon_data(Tray& t) {
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof nid;
  nid.hWnd = t.shell_wnd;
  nid.uID = kIconId;
  return nid;
}

// NIM_ADD can fail while Explorer is still starting (e.g. right after sign-in): it is tried twice here, and again on
// every TaskbarCreated.
void add_icon(Tray& t) {
  NOTIFYICONDATAW nid = icon_data(t);
  nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  nid.uCallbackMessage = WM_TRAY_CALLBACK;
  nid.hIcon = t.icon;
  wcscpy_s(nid.szTip, L"javil");
  t.icon_added = Shell_NotifyIconW(NIM_ADD, &nid) || Shell_NotifyIconW(NIM_ADD, &nid);
  if (!t.icon_added) return;
  nid.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

void set_icon(Tray& t, bool recording) {
  HICON next = make_tray_icon(t.settings.theme, recording, GetDpiForSystem());
  if (!next) return;
  NOTIFYICONDATAW nid = icon_data(t);
  nid.uFlags = NIF_ICON;
  nid.hIcon = next;
  Shell_NotifyIconW(NIM_MODIFY, &nid);
  if (t.icon) DestroyIcon(t.icon);
  t.icon = next;
}

void show_balloon(Tray& t, const std::wstring& title, const std::wstring& body, const std::wstring& path) {
  NOTIFYICONDATAW nid = icon_data(t);
  nid.uFlags = NIF_INFO;
  wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
  wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
  nid.dwInfoFlags = NIIF_NONE;
  Shell_NotifyIconW(NIM_MODIFY, &nid);
  t.balloon_path = path;
}

HotkeyOps hotkey_ops(Tray& t) {
  return {[&t](HotkeyAction a, Hotkey h) {
            return RegisterHotKey(t.msg_wnd, static_cast<int>(a) + 1, h.mods | MOD_NOREPEAT, h.vk) != FALSE;
          },
          [&t](HotkeyAction a) { UnregisterHotKey(t.msg_wnd, static_cast<int>(a) + 1); }};
}

// Registers the bindings from settings: the capture keys always; Stop, and the DRAW key this recording took, only
// while a recorder exists. Both drawing and its key are read when the recording starts, so a settings change applies
// from the next one.
void bind_hotkeys(Tray& t, bool with_recording_keys) {
  t.held = rebind_hotkeys(t.held, wanted_hotkeys(t.settings.hotkeys, t.draw_key), with_recording_keys,
                      t.settings.replay, hotkey_ops(t));
}

// A recording starts or ends: only Stop and Draw are registered or released; the capture keys stay held.
void set_recording_hotkeys(Tray& t, bool on) {
  t.draw_key = on && t.settings.drawing ? t.settings.hotkeys[static_cast<size_t>(HotkeyAction::Draw)] : Hotkey{};
  t.held = bind_recording_hotkeys(t.held, wanted_hotkeys(t.settings.hotkeys, t.draw_key), on, hotkey_ops(t));
}

// Returns the event to feed back once the current batch of actions is done (a child that failed to start).
std::optional<TrayEvent> apply(Tray& t, const TrayAction& a) {
  return std::visit(
      [&](const auto& x) -> std::optional<TrayEvent> {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, SpawnRecorder>) {
          t.recorder = start_process(own_exe_path(), L"--record " + widen(x.mode));
          if (!t.recorder) return RecorderExited{};
        } else if constexpr (std::is_same_v<T, SendStop>) {
          if (t.recorder_wnd) PostMessageW(t.recorder_wnd, WM_JAVIL_STOP, 0, 0);  // never SendMessage: no deadlock
        } else if constexpr (std::is_same_v<T, SendDraw>) {
          if (t.recorder_wnd) {  // only to our own recorder
            // The hotkey gave the tray the foreground right; drawing takes the keyboard, so the recorder gets it.
            DWORD pid = 0;
            GetWindowThreadProcessId(t.recorder_wnd, &pid);
            if (pid) AllowSetForegroundWindow(pid);
            PostMessageW(t.recorder_wnd, WM_JAVIL_DRAW, 0, 0);
          }
        } else if constexpr (std::is_same_v<T, SpawnSettings>) {
          t.settings_proc = start_process(own_exe_path(), x.intro ? L"--settings --intro" : L"--settings");
          if (!t.settings_proc) return SettingsExited{};
        } else if constexpr (std::is_same_v<T, SpawnShot>) {
          if (HANDLE h = start_process(own_exe_path(), L"--shot")) CloseHandle(h);  // it ends on its own
        } else if constexpr (std::is_same_v<T, SpawnGif>) {
          if (HANDLE h = start_process(own_exe_path(), L"--gif")) CloseHandle(h);
        } else if constexpr (std::is_same_v<T, FocusSettings>) {
          HWND w = FindWindowW(kSettingsClass, nullptr);
          if (!w) w = FindWindowW(kIntroClass, nullptr);  // Settings is still showing its intro
          if (w) SetForegroundWindow(w);
        } else if constexpr (std::is_same_v<T, RegisterStop>) {
          set_recording_hotkeys(t, true);
        } else if constexpr (std::is_same_v<T, UnregisterStop>) {
          set_recording_hotkeys(t, false);
        } else if constexpr (std::is_same_v<T, IconRecording>) {
          set_icon(t, true);
        } else if constexpr (std::is_same_v<T, IconIdle>) {
          set_icon(t, false);
        } else if constexpr (std::is_same_v<T, NotifySaved>) {
          show_balloon(t, saved_title(), saved_body(x.info), x.info.path);
        } else if constexpr (std::is_same_v<T, NotifyFailed>) {
          show_balloon(t, failed_title(), failed_body(x.warnings), L"");
        }
        return std::nullopt;
      },
      a);
}

void feed(Tray& t, const TrayEvent& e) {
  if (std::holds_alternative<RecorderExited>(e)) t.recorder_wnd = nullptr;
  std::vector<TrayEvent> follow_ups;
  for (const TrayAction& a : t.ctl.on(e)) {
    if (auto next = apply(t, a)) follow_ups.push_back(*next);
  }
  for (const TrayEvent& next : follow_ups) feed(t, next);
}

void reload(Tray& t) {
  t.settings = load_settings(settings_path());
  bind_hotkeys(t, t.ctl.recorder_running());  // releases every old binding before taking the new ones
  set_icon(t, t.ctl.recording());
  sync_autostart(t.settings.start_with_windows);
}

void open_recordings_folder(Tray& t) {
  std::wstring dir = choose_save_dir(t.settings.save_dir, default_save_dir(), ensure_dir).dir;
  run_explorer(quoted(dir));
}

void show_menu(Tray& t, int x, int y) {
  HMENU m = CreatePopupMenu();
  if (!m) return;
  bool busy = t.ctl.recorder_running();
  if (busy) {
    AppendMenuW(m, MF_STRING, kMenuStop, L"Stop recording");
  } else {
    AppendMenuW(m, MF_STRING, kMenuCapture + static_cast<UINT>(HotkeyAction::Region), L"Record region");
  }
  UINT capture_flags = MF_STRING | (busy ? MF_GRAYED : 0u);
  AppendMenuW(m, capture_flags, kMenuCapture + static_cast<UINT>(HotkeyAction::DesktopRegion),
              L"Record desktop region");
  AppendMenuW(m, capture_flags, kMenuCapture + static_cast<UINT>(HotkeyAction::Window), L"Record window");
  AppendMenuW(m, capture_flags, kMenuCapture + static_cast<UINT>(HotkeyAction::FullScreen), L"Record full screen");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kMenuCapture + static_cast<UINT>(HotkeyAction::Screenshot), L"Take screenshot");
  AppendMenuW(m, MF_STRING, kMenuCapture + static_cast<UINT>(HotkeyAction::Gif), L"Record GIF");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kMenuOpenFolder, L"Open recordings folder");
  AppendMenuW(m, MF_STRING, kMenuSettings, L"Settings");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kMenuQuit, L"Quit");

  SetForegroundWindow(t.shell_wnd);  // so the menu closes when the user clicks elsewhere
  UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
  UINT cmd = static_cast<UINT>(
      TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | align, x, y,
                       t.shell_wnd, nullptr));
  PostMessageW(t.shell_wnd, WM_NULL, 0, 0);
  DestroyMenu(m);

  if (cmd >= kMenuCapture && cmd <= kMenuCapture + static_cast<UINT>(HotkeyAction::Gif)) {
    feed(t, MenuCapture{static_cast<HotkeyAction>(cmd - kMenuCapture)});
  } else if (cmd == kMenuStop) {
    feed(t, MenuStop{});
  } else if (cmd == kMenuOpenFolder) {
    open_recordings_folder(t);
  } else if (cmd == kMenuSettings) {
    feed(t, MenuSettings{});
  } else if (cmd == kMenuQuit) {
    if (!t.ctl.recorder_running()) {
      PostQuitMessage(0);
    } else if (!t.quitting) {
      // Stop (through the controller, so a recorder that has not said hello yet gets it too), then wait for the
      // recorder to finalize the clip and exit, so its notification is shown. message_loop quits after that.
      t.quitting = true;
      t.quit_deadline = GetTickCount64() + kQuitWaitMs;
      feed(t, MenuStop{});
    }
  }
}

LRESULT try_hotkey(Tray& t, const TryHotkeyMsg& m) {
  return try_hotkey_reply(t.held, m, [&t](Hotkey h) {
    if (!RegisterHotKey(t.msg_wnd, kScratchHotkeyId, h.mods | MOD_NOREPEAT, h.vk)) return false;
    UnregisterHotKey(t.msg_wnd, kScratchHotkeyId);
    return true;
  });
}

// The sender's window (WM_COPYDATA's wParam) belongs to the recorder process this tray started.
bool from_our_recorder(const Tray& t, HWND sender) {
  if (!t.recorder || !sender) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(sender, &pid);
  return pid != 0 && pid == GetProcessId(t.recorder);
}

LRESULT on_copydata(Tray& t, HWND sender, const COPYDATASTRUCT& cd) {
  switch (cd.dwData) {
    case kCopyRecorderHello: {
      if (cd.cbData != sizeof(uint64_t) || !cd.lpData || !t.ctl.recorder_running() || !from_our_recorder(t, sender))
        return FALSE;
      uint64_t hwnd;
      std::memcpy(&hwnd, cd.lpData, sizeof hwnd);
      t.recorder_wnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(hwnd));
      if (!from_our_recorder(t, t.recorder_wnd)) {  // Stop goes only to a window of that process
        t.recorder_wnd = nullptr;
        return FALSE;
      }
      feed(t, RecorderHello{});
      return TRUE;
    }
    case kCopyRecordingStarted:
      if (!from_our_recorder(t, sender)) return FALSE;
      feed(t, RecordingStarted{});
      return TRUE;
    case kCopyResult: {
      if (cd.cbData != sizeof(RecordResultMsg) || !cd.lpData || !from_our_recorder(t, sender)) return FALSE;
      RecorderResult r{};
      std::memcpy(&r.msg, cd.lpData, sizeof r.msg);
      r.msg.path[MAX_PATH - 1] = L'\0';
      if (!result_path_ok(r.msg.path)) return FALSE;  // the path ends up on explorer.exe's command line
      feed(t, r);
      return TRUE;
    }
    case kCopyTryHotkey: {
      if (cd.cbData != sizeof(TryHotkeyMsg) || !cd.lpData) return kTryHotkeyNotAllowed;
      TryHotkeyMsg m;
      std::memcpy(&m, cd.lpData, sizeof m);
      return try_hotkey(t, m);
    }
  }
  return FALSE;
}

// kTrayClass (message-only): hotkeys and every IPC message. Nothing else can address it by broadcast.
LRESULT CALLBACK msg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Tray* t = g_tray;
  if (!t) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_HOTKEY: {
      int id = static_cast<int>(wp);
      if (id == kStopHotkeyId) {
        feed(*t, StopHotkey{});
      } else if (id == kDrawHotkeyId) {
        feed(*t, DrawHotkey{});
      } else if (id >= 1 && id < kStopHotkeyId) {
        feed(*t, CaptureHotkey{static_cast<HotkeyAction>(id - 1)});
      }
      return 0;
    }
    case WM_COPYDATA:
      return on_copydata(*t, reinterpret_cast<HWND>(wp), *reinterpret_cast<const COPYDATASTRUCT*>(lp));
    case WM_JAVIL_RELOAD:
      reload(*t);
      return 0;
    case WM_JAVIL_OPEN_SETTINGS:
      feed(*t, OpenSettingsRequest{});
      return 0;
    case WM_JAVIL_QUERY_HELD:  // Settings: which capture keys did RegisterHotKey give us
      return held_reply(t->held);
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// kShellClass (hidden top-level): only TaskbarCreated and the notify icon's callback.
LRESULT CALLBACK shell_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Tray* t = g_tray;
  if (!t) return DefWindowProcW(hwnd, msg, wp, lp);
  if (t->taskbar_created && msg == t->taskbar_created) {  // Explorer (re)started: the icon is gone
    add_icon(*t);
    return 0;
  }
  switch (msg) {
    case WM_TRAY_CALLBACK:
      switch (LOWORD(lp)) {  // NOTIFYICON_VERSION_4: event in LOWORD(lParam), anchor point in wParam
        case NIN_SELECT:
          feed(*t, TrayLeftClick{});
          break;
        case WM_CONTEXTMENU:
          show_menu(*t, GET_X_LPARAM(wp), GET_Y_LPARAM(wp));
          break;
        case NIN_BALLOONUSERCLICK:
          if (!t->balloon_path.empty()) run_explorer(L"/select," + quoted(t->balloon_path));
          break;
      }
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

bool create_windows(Tray& t) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = msg_proc;
  wc.hInstance = t.inst;
  wc.lpszClassName = kTrayClass;
  if (!RegisterClassExW(&wc)) return false;
  wc.lpfnWndProc = shell_proc;
  wc.lpszClassName = kShellClass;
  if (!RegisterClassExW(&wc)) return false;
  t.msg_wnd = CreateWindowExW(0, kTrayClass, L"javil", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, t.inst, nullptr);
  t.shell_wnd =
      CreateWindowExW(WS_EX_TOOLWINDOW, kShellClass, L"javil", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, t.inst, nullptr);
  return t.msg_wnd && t.shell_wnd;
}

// Blocks in MsgWaitForMultipleObjectsEx on the child process handles and the message queue: no timers, no threads.
// While quitting it also wakes at quit_deadline.
int message_loop(Tray& t) {
  for (;;) {
    if (t.quitting && !t.recorder) return 0;  // the recorder finalized, sent its result and exited
    DWORD timeout = INFINITE;
    if (t.quitting) {
      const ULONGLONG now = GetTickCount64();
      if (now >= t.quit_deadline) return 0;  // it did not exit in time: it still saves on its own
      timeout = DWORD(t.quit_deadline - now);
    }
    HANDLE handles[2];
    bool is_recorder[2];
    DWORD n = 0;
    if (t.recorder) {
      handles[n] = t.recorder;
      is_recorder[n++] = true;
    }
    if (t.settings_proc) {
      handles[n] = t.settings_proc;
      is_recorder[n++] = false;
    }

    DWORD r = MsgWaitForMultipleObjectsEx(n, handles, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (r == WAIT_TIMEOUT) continue;  // only while quitting: the top of the loop gives up
    if (r < WAIT_OBJECT_0 + n) {
      DWORD i = r - WAIT_OBJECT_0;
      CloseHandle(handles[i]);  // drop it from the wait set before anything else
      if (is_recorder[i]) {
        t.recorder = nullptr;
        feed(t, RecorderExited{});
      } else {
        t.settings_proc = nullptr;
        feed(t, SettingsExited{});
      }
      continue;
    }
    if (r != WAIT_OBJECT_0 + n) return 1;  // WAIT_FAILED: never spin

    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) return static_cast<int>(msg.wParam);
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
}

}  // namespace

std::wstring own_exe_path() {
  std::wstring buf(MAX_PATH, L'\0');
  for (;;) {
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0) return {};
    if (n < buf.size()) {
      buf.resize(n);
      return buf;
    }
    buf.resize(buf.size() * 2);
  }
}

int run_tray(bool autostart) {
  HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
  if (!mutex) return 1;
  if (GetLastError() == ERROR_ALREADY_EXISTS) {  // a tray is already running: it opens Settings
    if (HWND tray = FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr)) {
      DWORD pid = 0;
      GetWindowThreadProcessId(tray, &pid);
      AllowSetForegroundWindow(pid);
      PostMessageW(tray, WM_JAVIL_OPEN_SETTINGS, 0, 0);
    }
    CloseHandle(mutex);
    return 0;
  }

  // No text input happens here. Without this, opening the tray menu starts Text Services (TSF), which leaves
  // extra modules and thread-pool threads behind in the resident process.
  ImmDisableIME(static_cast<DWORD>(-1));
  Tray t;
  t.inst = GetModuleHandleW(nullptr);
  const std::wstring ini = settings_path();
  const bool first_run = GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES;
  t.settings = load_settings(ini);
  g_tray = &t;
  int code = 1;
  if (create_windows(t)) {
    t.taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    t.icon = make_tray_icon(t.settings.theme, false, GetDpiForSystem());
    add_icon(t);
    bind_hotkeys(t, false);
    refresh_autostart();
    if (first_run && t.icon_added) {
      // Once: the icon is easy to miss under the hidden icons arrow. Writing the defaults makes the next start a
      // normal one.
      show_balloon(t, first_run_title(), first_run_body(t.settings.hotkeys[size_t(HotkeyAction::Region)]), L"");
      save_settings(ini, t.settings);
    }
    if (!autostart) feed(t, StartupIntro{});  // opened by hand: the intro, then Settings
    code = message_loop(t);

    NOTIFYICONDATAW nid = icon_data(t);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    t.held = rebind_hotkeys(t.held, {}, false, false, hotkey_ops(t));  // release everything
  }
  if (t.recorder) CloseHandle(t.recorder);
  if (t.settings_proc) CloseHandle(t.settings_proc);
  if (t.icon) DestroyIcon(t.icon);
  if (t.shell_wnd) DestroyWindow(t.shell_wnd);
  if (t.msg_wnd) DestroyWindow(t.msg_wnd);
  g_tray = nullptr;
  CloseHandle(mutex);
  return code;
}

}  // namespace javil
