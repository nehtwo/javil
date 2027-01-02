#include "tray/tray_app.h"

#include <imm.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <windowsx.h>

#include <array>
#include <cstring>
#include <cwchar>
#include <atomic>
#include <mutex>
#include <optional>
#include <random>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/clip_edit.h"
#include "core/failure_log.h"
#include "core/format.h"
#include "core/gabriel.h"
#include "core/hotkey.h"
#include "core/hotkey_catch.h"
#include "core/hotkey_registry.h"
#include "core/ipc.h"
#include "core/panel_ctl.h"
#include "core/replay_buffer.h"
#include "core/replay_logic.h"
#include "core/replay_watch.h"
#include "core/session_files.h"
#include "core/settings.h"
#include "core/symbols.h"
#include "core/tray_logic.h"
#include "tray/game_watch.h"

namespace javil {

namespace {

constexpr UINT WM_TRAY_CALLBACK = WM_APP + 10;
constexpr UINT kIconId = 1;
// Hotkey ids are the HotkeyAction index + 1; the scratch id is only held inside a kCopyTryHotkey request.
constexpr int kStopHotkeyId = 1 + static_cast<int>(HotkeyAction::Stop);
constexpr int kDrawHotkeyId = 1 + static_cast<int>(HotkeyAction::Draw);
constexpr int kMarkHotkeyId = 1 + static_cast<int>(HotkeyAction::Mark);
constexpr int kSaveReplayHotkeyId = 1 + static_cast<int>(HotkeyAction::SaveReplay);
constexpr int kScratchHotkeyId = 0x100;
// Timers on the message window: the game poll (only while replay is on), the replay child's stop deadline and its
// save's time limit.
constexpr UINT_PTR kPollTimerId = 1;
constexpr UINT_PTR kReplayStopTimerId = 2;
constexpr UINT_PTR kReplaySaveTimerId = 3;  // a save's time limit (quit_wait_ms with a save in flight)
constexpr UINT_PTR kDesktopRetryTimerId = 4;  // retries a desktop replay that could not capture the main monitor
constexpr UINT kPollMs = 3000;
constexpr UINT kDesktopRetryMs = 60000;
constexpr UINT kReplayStopMs = 3000;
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
  int header_line = 0;  // the line Settings shows beside its wordmark, for as long as the tray runs
  int symbol = 0;       // and its close button, which also dims the screen while picking (core/symbols.h)
  HWND recorder_wnd = nullptr;  // from the recorder's Hello
  ULONGLONG recording_from = 0;  // GetTickCount64 when the recording started
  Hotkey draw_key{};  // the DRAW key this recording took (empty: none, or drawing off); a settings reload keeps it
  HeldHotkeys held{};  // what is registered under each action id (id = action index + 1)
  KeyCatcher caught;   // held keys RegisterHotKey refused (another app has them): the keyboard listener fires these
  std::mutex caught_mu;  // guards `caught`: the tray thread edits it, the listener thread reads it
  std::thread hook_thread;  // owns the WH_KEYBOARD_LL hook; runs only while `caught` has a key
  DWORD hook_tid = 0;
  std::atomic<DWORD> hook_error{0};  // why the listener's hook could not be installed (0: it was, or never tried)
  uint32_t keys_warned = 0;  // HotkeyAction bits of the taken keys the user was last told about
  std::wstring balloon_path;  // file selected when the last balloon is clicked; empty after a failure
  bool icon_added = false;
  std::wstring tip = idle_tooltip();  // kept for add_icon after an Explorer restart
  // Quit while a recorder or a replay runs: Stop was sent; the loop quits once both exited or at quit_deadline.
  bool quitting = false;
  ULONGLONG quit_deadline = 0;

  // Instant replay.
  HANDLE replay = nullptr;            // the --replay child; one at a time
  HWND replay_wnd = nullptr;          // from its Hello (message-only)
  bool replay_killed = false;         // we terminated it: its save may have left a .part behind
  bool replay_stop_pending = false;   // SendReplayStop came before Hello
  Settings spawn_settings;            // what the last replay child read at its start (LENGTH, a restart on reload)
  HANDLE gif = nullptr;               // the --gif child the controller waits for (GifExited)
  HANDLE game = nullptr;              // the tracked game, opened with SYNCHRONIZE only
  uint32_t game_pid = 0;
  std::wstring game_path;             // its exe, checked against the lists on reload
  bool game_in_library = false;       // it lay under a library folder when it was tracked
  bool polling = false;               // the poll timer is set
  bool retrying = false;              // the desktop retry timer is set
  FrontEdge front;
  GameRules rules;
  bool rules_built = false;
  ULONGLONG rules_tick = 0;
  std::wstring seen_file;             // replay_seen.txt
  SeenGames seen;
  bool seen_loaded = false;
};

// How long a replay save may run: from the clip's estimated size at the settings the child started with.
uint64_t save_limit_ms(const Tray& t) {
  const Settings& s = t.spawn_settings;
  const uint64_t estimate = replay_estimate_bytes(s.bitrate_mbps, clamp_replay_minutes(s.replay_minutes),
                                                  sound_track_count(s, true));
  return replay_save_limit_ms(s.replay_minutes, estimate);
}

// A killed child leaves its save's .part behind: remove it from the folder it was spawned with (and the default one,
// where the child falls back when that folder is unusable).
void delete_killed_parts(Tray& t) {
  t.replay_killed = false;
  const std::wstring def = default_save_dir();
  const std::wstring& dir = t.spawn_settings.save_dir;
  delete_replay_parts(dir.empty() ? def : dir);
  if (!dir.empty() && dir != def) delete_replay_parts(def);
}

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

// A child that never takes the foreground (the replay, started from the game poll): no app-starting cursor, no
// foreground right passed on, not suspended. Returns the process handle (thread handle closed), or nullptr.
HANDLE start_background_process(const std::wstring& exe, const std::wstring& args) {
  std::wstring cmd = quoted(exe) + L" " + args;
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_FORCEOFFFEEDBACK;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
  CloseHandle(pi.hThread);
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
  wcsncpy_s(nid.szTip, t.tip.c_str(), _TRUNCATE);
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

void set_tooltip(Tray& t, const std::wstring& text) {
  t.tip = text;
  NOTIFYICONDATAW nid = icon_data(t);
  nid.uFlags = NIF_TIP | NIF_SHOWTIP;
  wcsncpy_s(nid.szTip, t.tip.c_str(), _TRUNCATE);
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// False: Windows did not take it.
bool show_balloon(Tray& t, const std::wstring& title, const std::wstring& body, const std::wstring& path) {
  NOTIFYICONDATAW nid = icon_data(t);
  nid.uFlags = NIF_INFO;
  wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
  wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
  nid.dwInfoFlags = NIIF_NONE;
  if (!Shell_NotifyIconW(NIM_MODIFY, &nid)) return false;
  t.balloon_path = path;
  return true;
}

UINT current_mods() {
  UINT m = 0;
  if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= MOD_CONTROL;
  if (GetAsyncKeyState(VK_MENU) & 0x8000) m |= MOD_ALT;
  if (GetAsyncKeyState(VK_SHIFT) & 0x8000) m |= MOD_SHIFT;
  if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) m |= MOD_WIN;
  return m;
}

// Runs on the listener thread, for every key press on the desktop: it must stay quick. It never swallows a key, so
// the app that holds the combination still sees it. It only takes the short catcher lock, never waits for the tray.
LRESULT CALLBACK key_hook_proc(int code, WPARAM wp, LPARAM lp) {
  Tray* t = g_tray;
  if (code == HC_ACTION && t && t->msg_wnd) {
    const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
    const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
    const bool up = wp == WM_KEYUP || wp == WM_SYSKEYUP;
    if (down || up) {
      const UINT mods = down ? current_mods() : 0;
      int id = 0;
      {
        std::lock_guard<std::mutex> lock(t->caught_mu);
        id = t->caught.on_key(k->vkCode, mods, down);
      }
      if (id) PostMessageW(t->msg_wnd, WM_HOTKEY, static_cast<WPARAM>(id), MAKELPARAM(0, k->vkCode));
    }
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

// The listener thread: installs the hook, pumps messages until WM_QUIT, removes the hook. A low-level hook is called
// on its installing thread, so keeping that thread free of the tray's blocking work keeps every key press prompt.
void key_hook_thread(HINSTANCE inst, HANDLE ready, DWORD* tid_out) {
  MSG msg;
  PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // creates the queue, so WM_QUIT can reach it
  *tid_out = GetCurrentThreadId();
  HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, key_hook_proc, inst, 0);
  if (!hook && g_tray) g_tray->hook_error = GetLastError();
  SetEvent(ready);
  if (!hook) return;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
  }
  UnhookWindowsHookEx(hook);
}

// The listener exists only while some key is caught, so with every key registered normally javil has no hook.
void sync_key_hook(Tray& t) {
  bool want;
  {
    std::lock_guard<std::mutex> lock(t.caught_mu);
    want = !t.caught.empty();
  }
  if (want && !t.hook_thread.joinable()) {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    t.hook_thread = std::thread(key_hook_thread, t.inst, ready, &t.hook_tid);
    WaitForSingleObject(ready, 2000);  // the thread never waits on us
    CloseHandle(ready);
  } else if (!want && t.hook_thread.joinable()) {
    PostThreadMessageW(t.hook_tid, WM_QUIT, 0, 0);
    t.hook_thread.join();
    t.hook_tid = 0;
  }
}

HotkeyOps hotkey_ops(Tray& t) {
  return {[&t](HotkeyAction a, Hotkey h) {
            const int id = static_cast<int>(a) + 1;
            if (RegisterHotKey(t.msg_wnd, id, h.mods | MOD_NOREPEAT, h.vk)) return true;
            {
              std::lock_guard<std::mutex> lock(t.caught_mu);
              t.caught.add(id, h);
            }
            // another app holds it: catch it with the listener instead
            sync_key_hook(t);
            return true;
          },
          [&t](HotkeyAction a) {
            const int id = static_cast<int>(a) + 1;
            UnregisterHotKey(t.msg_wnd, id);
            {
              std::lock_guard<std::mutex> lock(t.caught_mu);
              t.caught.remove(id);
            }
            sync_key_hook(t);
          }};
}

// Registers the bindings from settings: the capture keys always; MARK A MOMENT while a recorder exists or instant replay is on; Stop, and the DRAW key this recording took, only
// while a recorder exists. Both drawing and its key are read when the recording starts, so a settings change applies
// from the next one.
void bind_hotkeys(Tray& t, bool with_recording_keys) {
  t.held = rebind_hotkeys(t.held, wanted_hotkeys(t.settings.hotkeys, t.draw_key), with_recording_keys,
                      t.settings.replay, hotkey_ops(t));
}

// After the capture keys were (re)taken: tells the user, once per new key, about keys another program holds, which
// only the listener catches and which a game or program run as administrator hides from it. Stop and Draw, taken
// only while recording, are left out: the control bar stops a recording too.
void warn_taken_keys(Tray& t) {
  uint32_t taken;
  {
    std::lock_guard<std::mutex> lock(t.caught_mu);
    taken = t.caught.id_mask();
  }
  taken &= ~((1u << int(HotkeyAction::Stop)) | (1u << int(HotkeyAction::Draw)));
  if (!t.settings.replay) taken &= ~(1u << int(HotkeyAction::Mark));  // then it is theirs as well
  if (const DWORD err = t.hook_error.exchange(0))
    log_failure(L"keys: the keyboard listener could not start, error " + std::to_wstring(err));
  const auto w = taken_keys_warning(taken, t.keys_warned, t.settings.hotkeys);
  if (w) log_failure(w->log);
  if (!t.icon_added) return;  // no balloon can show yet (sign-in, Explorer restarting): told on the next change
  if (w) show_balloon(t, w->title, w->body, L"");
  t.keys_warned = taken;
}

// SEPARATE TRACKS was switched on for an older settings file: said once, when instant replay is on.
void tell_tracks_notice(Tray& t) {
  const std::wstring ini = settings_path();
  const auto step =
      tracks_notice_step(tracks_notice_waits(ini), t.settings.replay, t.settings.separate_tracks, t.icon_added);
  if (step == TracksNotice::Drop || (step == TracksNotice::Show && show_balloon(t, tracks_notice_title(), tracks_notice_body(), L"")))
    clear_tracks_notice(ini);
}

// A recording starts or ends: only Stop, Draw and, without instant replay, Mark are registered or released; the capture keys stay held.
void set_recording_hotkeys(Tray& t, bool on) {
  t.draw_key = on && t.settings.drawing ? t.settings.hotkeys[static_cast<size_t>(HotkeyAction::Draw)] : Hotkey{};
  t.held = bind_recording_hotkeys(t.held, wanted_hotkeys(t.settings.hotkeys, t.draw_key), on, t.settings.replay, hotkey_ops(t));
}

// Returns the event to feed back once the current batch of actions is done (a child that failed to start).
// This run's symbol, for every window the tray starts.
std::wstring cross_arg(const Tray& t) { return L" --cross " + std::to_wstring(t.symbol); }

std::optional<TrayEvent> apply(Tray& t, const TrayAction& a) {
  return std::visit(
      [&](const auto& x) -> std::optional<TrayEvent> {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, SpawnRecorder>) {
          t.recorder = start_process(own_exe_path(), L"--record " + widen(x.mode) + cross_arg(t));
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
        } else if constexpr (std::is_same_v<T, SendMark>) {
          if (const HWND to = x.replay ? t.replay_wnd : t.recorder_wnd) PostMessageW(to, WM_JAVIL_MARK, 0, 0);
        } else if constexpr (std::is_same_v<T, SpawnSettings>) {
          t.settings_proc = start_process(
              own_exe_path(), L"--settings --line " + std::to_wstring(t.header_line) + cross_arg(t) + (x.intro ? L" --intro" : L""));
          if (!t.settings_proc) return SettingsExited{};
        } else if constexpr (std::is_same_v<T, SpawnShot>) {
          if (HANDLE h = start_process(own_exe_path(), L"--shot" + cross_arg(t))) CloseHandle(h);  // it ends on its own
        } else if constexpr (std::is_same_v<T, SpawnGif>) {
          HANDLE h = start_process(own_exe_path(), L"--gif" + cross_arg(t));
          if (!h) {
            if (!t.gif) return GifExited{};  // a failed second --gif leaves the running one tracked
          } else if (!t.gif) {
            t.gif = h;
          } else {
            CloseHandle(h);  // a second --gif only tells the first to stop, then exits
          }
        } else if constexpr (std::is_same_v<T, SpawnReplay>) {
          if (t.replay) return std::nullopt;  // one child at a time (the controller waits for ReplayExited)
          t.replay_wnd = nullptr;
          t.replay_stop_pending = false;
          t.replay_killed = false;
          t.spawn_settings = t.settings;  // what the child reads at its start
          std::wstring args = x.mode == ReplayMode::Auto      ? std::wstring(L"--replay auto")
                              : x.mode == ReplayMode::Desktop ? std::wstring(L"--replay desktop")
                                                              : L"--replay " + std::to_wstring(x.pid);
          if (x.no_session_pid) args += L" --no-session " + std::to_wstring(x.no_session_pid);
          t.replay = start_background_process(own_exe_path(), args);
          if (!t.replay) return ReplayExited{};
        } else if constexpr (std::is_same_v<T, SendReplayTarget>) {
          if (t.replay_wnd) PostMessageW(t.replay_wnd, WM_JAVIL_REPLAY_TARGET, x.pid, 0);  // never SendMessage
        } else if constexpr (std::is_same_v<T, SendReplayStop>) {
          if (t.replay_wnd) {
            PostMessageW(t.replay_wnd, WM_JAVIL_STOP, 0, 0);  // never SendMessage
          } else if (t.replay) {
            t.replay_stop_pending = true;  // posted on its Hello
          }
        } else if constexpr (std::is_same_v<T, SendSaveReplay>) {
          if (t.replay_wnd) PostMessageW(t.replay_wnd, WM_JAVIL_SAVE_REPLAY, 0, 0);
        } else if constexpr (std::is_same_v<T, KillReplay>) {
          KillTimer(t.msg_wnd, kReplayStopTimerId);
          if (t.replay) {
            t.replay_killed = true;
            TerminateProcess(t.replay, 1);  // our own child only; ReplayExited once its handle signals
          }
        } else if constexpr (std::is_same_v<T, StartReplaySaveTimer>) {
          SetTimer(t.msg_wnd, kReplaySaveTimerId, UINT(save_limit_ms(t)), nullptr);
        } else if constexpr (std::is_same_v<T, StartReplayStopTimer>) {
          SetTimer(t.msg_wnd, kReplayStopTimerId, kReplayStopMs, nullptr);
        } else if constexpr (std::is_same_v<T, SetTooltip>) {
          set_tooltip(t, x.text);
        } else if constexpr (std::is_same_v<T, NotifyReplaySaved>) {
          show_balloon(t, replay_saved_title(), saved_body(x.info), x.info.path);  // the child played the sound
        } else if constexpr (std::is_same_v<T, FinishSessions>) {
          std::thread([dir = t.settings.save_dir] {  // the drive may be asleep, or far away: nothing waits for it
            if (has_session_part(sessions_root(default_save_dir())) || (!dir.empty() && has_session_part(sessions_root(dir))))
              if (const HANDLE h = start_background_process(own_exe_path(), L"--finish-sessions")) CloseHandle(h);  // it ends on its own
          }).detach();
        } else if constexpr (std::is_same_v<T, NotifySessionStopped>) {
          log_failure(L"session: stopped, reason " + std::to_wstring(x.reason));
          show_balloon(t, session_stopped_title(), session_stopped_body(x.reason), L"");
        } else if constexpr (std::is_same_v<T, NotifyNoReplay>) {
          show_balloon(t, no_replay_title(), no_replay_body(t.settings.replay, x.nothing_buffered, replay_films_screen(t.settings.replay_mode),
                                                          t.ctl.replay_blocked(),
                                                          t.ctl.recorder_running() || t.gif != nullptr,
                                                          t.ctl.replay_nogpu_blocked()), L"");
        } else if constexpr (std::is_same_v<T, NotifyReplayFailed>) {
          log_failure(L"replay: the clip was not saved, " + failure_detail(0, x.warnings));
          show_balloon(t, replay_failed_title(x.warnings), replay_failed_body(x.warnings), failure_log_path());
        } else if constexpr (std::is_same_v<T, FocusSettings>) {
          HWND w = FindWindowW(kSettingsClass, nullptr);
          if (!w) w = FindWindowW(kIntroClass, nullptr);  // Settings is still showing its intro
          if (w) SetForegroundWindow(w);
        } else if constexpr (std::is_same_v<T, RegisterStop>) {
          set_recording_hotkeys(t, true);
        } else if constexpr (std::is_same_v<T, UnregisterStop>) {
          set_recording_hotkeys(t, false);
        } else if constexpr (std::is_same_v<T, IconRecording>) {
          t.recording_from = GetTickCount64();
          set_icon(t, true);
        } else if constexpr (std::is_same_v<T, IconIdle>) {
          set_icon(t, false);
        } else if constexpr (std::is_same_v<T, NotifySaved>) {
          show_balloon(t, saved_title(), saved_body(x.info), x.info.path);
        } else if constexpr (std::is_same_v<T, NotifyFailed>) {
          show_balloon(t, failed_title(), failed_body(x.warnings), failure_log_path());
        }
        return std::nullopt;
      },
      a);
}

// The retry timer runs only while the controller reports a desktop cant-capture block.
void sync_retry_timer(Tray& t) {
  const bool want = t.ctl.desktop_cant_blocked();
  if (want == t.retrying) return;
  if (want) {
    t.retrying = SetTimer(t.msg_wnd, kDesktopRetryTimerId, kDesktopRetryMs, nullptr) != 0;
  } else {
    KillTimer(t.msg_wnd, kDesktopRetryTimerId);
    t.retrying = false;
  }
}

void feed(Tray& t, const TrayEvent& e) {
  if (std::holds_alternative<RecorderExited>(e)) t.recorder_wnd = nullptr;
  std::vector<TrayEvent> follow_ups;
  for (const TrayAction& a : t.ctl.on(e)) {
    if (auto next = apply(t, a)) follow_ups.push_back(*next);
  }
  for (const TrayEvent& next : follow_ups) feed(t, next);
  sync_retry_timer(t);
}

void rebuild_rules(Tray& t) {
  t.rules = build_game_rules(t.settings);
  t.rules_built = true;
  t.rules_tick = GetTickCount64();
}

// replay_seen.txt gets each recognised game's path once (Settings lists them).
void note_seen(Tray& t, const std::wstring& exe) {
  if (!t.seen_loaded) {
    t.seen_file = replay_seen_path();
    t.seen = load_seen(t.seen_file);
    t.seen_loaded = true;
  }
  if (t.seen.add(exe) && !t.seen_file.empty()) append_seen(t.seen_file, exe);
}

// Every 3 s while replay is on. The first recognised game is tracked (its exit handle is held) until it exits;
// another game in front meanwhile counts as the tracked one leaving the front.
void poll_game(Tray& t) {
  if (!t.settings.replay || !replay_follows_games(t.settings.replay_mode) || t.quitting) return;  // DESKTOP needs no game
  if (!t.rules_built) rebuild_rules(t);
  std::optional<FrontGame> g = poll_front(t.rules);
  if (!g && rules_rebuild_due(GetTickCount64(), t.rules_tick)) {  // a game installed since the last build
    rebuild_rules(t);
    g = poll_front(t.rules);
  }
  uint32_t front = 0;
  if (g) {
    note_seen(t, g->path);
    if (!t.game) {
      // SYNCHRONIZE only: the tray just waits for the game to end (anti-cheat).
      if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, g->pid)) {
        t.game = h;
        t.game_pid = g->pid;
        t.game_path = g->path;
        GameRules library = t.rules;  // the folders alone: was it a game without being added?
        library.added.clear();
        library.excluded.clear();
        t.game_in_library = classify_game(library, g->path).has_value();
      }
    }
    if (t.game) front = g->pid;  // no handle: not tracked, so the controller is not told yet
  }
  switch (t.front.step(t.game_pid, front)) {
    case PollStep::Front: feed(t, GameFront{g->pid, g->name}); break;
    case PollStep::LeftFront: feed(t, GameLeftFront{}); break;
    case PollStep::None: break;
  }
}

void set_polling(Tray& t, bool on) {
  if (on == t.polling) return;
  if (on) {
    t.polling = SetTimer(t.msg_wnd, kPollTimerId, kPollMs, nullptr) != 0;
    return;
  }
  KillTimer(t.msg_wnd, kPollTimerId);
  t.polling = false;
  if (t.front.game_in_front) {  // no longer watched: its next GameFront is a new focus
    t.front.game_in_front = false;
    feed(t, GameLeftFront{});
  }
}

// The tracked game ended (its handle signalled) or stopped counting as a game.
void drop_game(Tray& t) {
  if (t.game) CloseHandle(t.game);
  t.game = nullptr;
  t.game_pid = 0;
  t.game_path.clear();
  t.game_in_library = false;
  t.front.game_in_front = false;
  feed(t, GameExited{});
}

void reload(Tray& t) {
  const Settings before = t.settings;
  t.settings = load_settings(settings_path());
  bind_hotkeys(t, t.ctl.recorder_running());  // releases every old binding before taking the new ones
  warn_taken_keys(t);
  tell_tracks_notice(t);
  set_icon(t, t.ctl.recording());
  sync_autostart(t.settings.start_with_windows);
  t.rules_built = false;  // added and excluded games, and installs, may have changed
  if (t.quitting) return;  // the replay is on its way out
  rebuild_rules(t);
  // The tracked game was excluded, or is no longer added: it frees the one-game slot as if it had exited (its exe
  // never classifies again, so it is not tracked again).
  if (t.game && tracked_game_dropped(t.settings.replay_games, t.settings.replay_excluded, t.game_path,
                                     t.game_in_library))
    drop_game(t);
  switch (replay_reload(before, t.settings, t.spawn_settings)) {
    case ReplayReload::SettingChanged: feed(t, ReplaySettingChanged{t.settings.replay, t.settings.replay_mode}); break;
    case ReplayReload::SettingsReloaded:  // the replay reads these at its start, so it restarts; the mode always arrives
      feed(t, ReplaySettingsReloaded{t.settings.replay_mode});
      break;
    case ReplayReload::None: break;
  }
  set_polling(t, t.settings.replay);
}

// Quit: a recorder finalizes its clip and a replay finishes a running save, within quit_wait_ms.
void begin_quit(Tray& t) {
  if (t.quitting) return;
  set_polling(t, false);
  if (!t.ctl.recorder_running() && !t.replay) {
    PostQuitMessage(0);
    return;
  }
  // Stop (through the controller, so a recorder that has not said hello yet gets it too), then wait for the
  // recorder to finalize the clip and exit, so its notification is shown. message_loop quits after that.
  t.quitting = true;
  t.quit_deadline =
      GetTickCount64() + (t.replay && t.ctl.save_in_flight() ? save_limit_ms(t) : kQuitWaitMs);
  feed(t, MenuStop{});                      // also drops a recording or GIF waiting for the replay to let go
  feed(t, ReplaySettingChanged{false, t.settings.replay_mode});    // Stop to the replay (killed after 3 s unless saving); no restart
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
    begin_quit(t);
  }
}

LRESULT try_hotkey(Tray& t, const TryHotkeyMsg& m) {
  return try_hotkey_reply(t.held, m, [&t](Hotkey h) {
    if (!RegisterHotKey(t.msg_wnd, kScratchHotkeyId, h.mods | MOD_NOREPEAT, h.vk)) return false;
    UnregisterHotKey(t.msg_wnd, kScratchHotkeyId);
    return true;
  });
}

// The window (WM_COPYDATA's wParam, or a Hello's payload) belongs to the child process `proc` this tray started.
bool from_child(HANDLE proc, HWND w) {
  if (!proc || !w) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  return pid != 0 && pid == GetProcessId(proc);
}

// The window belongs to a process of this same program: Settings starts the saving, not the tray.
bool from_own_program(HWND w) {
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  const HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
  if (!p) return false;
  wchar_t path[1024];
  DWORD n = DWORD(std::size(path));
  const bool ok = QueryFullProcessImageNameW(p, 0, path, &n) && _wcsicmp(path, own_exe_path().c_str()) == 0;
  CloseHandle(p);
  return ok;
}

// The replay process has ended, or only finishes its session's file by now: nothing of it is waited for or ended any more.
void let_go_of_replay(Tray& t) {
  if (t.replay) CloseHandle(t.replay);
  t.replay = nullptr;
  t.replay_wnd = nullptr;
  t.replay_stop_pending = false;
  KillTimer(t.msg_wnd, kReplayStopTimerId);
  KillTimer(t.msg_wnd, kReplaySaveTimerId);
}

bool from_our_recorder(const Tray& t, HWND sender) { return from_child(t.recorder, sender); }
bool from_our_replay(const Tray& t, HWND sender) { return from_child(t.replay, sender); }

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
    case kCopyReplayHello: {
      // A refusal (0) makes the child exit: only the replay process this tray started is answered.
      if (cd.cbData != sizeof(uint64_t) || !cd.lpData || !from_our_replay(t, sender)) return FALSE;
      uint64_t hwnd;
      std::memcpy(&hwnd, cd.lpData, sizeof hwnd);
      const HWND w = reinterpret_cast<HWND>(static_cast<uintptr_t>(hwnd));
      if (!from_our_replay(t, w)) return FALSE;  // Stop and Save go only to a window of that process
      t.replay_wnd = w;
      if (t.replay_stop_pending) {
        t.replay_stop_pending = false;
        PostMessageW(w, WM_JAVIL_STOP, 0, 0);
      }
      feed(t, ReplayHello{});
      return TRUE;
    }
    case kCopyReplayState: {
      if (cd.cbData != sizeof(ReplayStateMsg) || !cd.lpData || !from_our_replay(t, sender)) return FALSE;
      ReplayStateMsg m;
      std::memcpy(&m, cd.lpData, sizeof m);
      if (m.state == kReplayFinishing) {
        if (t.replay_killed) return TRUE;  // its end is on the way, and cleaned up after
        // A game that ended comes first here too: else the replay that ended with it reads as a failure.
        if (t.game && WaitForSingleObject(t.game, 0) == WAIT_OBJECT_0) drop_game(t);
        let_go_of_replay(t);
      }
      feed(t, ReplayState{m.state});
      return TRUE;
    }
    case kCopySessionStopped: {
      if (cd.cbData != sizeof(SessionStoppedMsg) || !cd.lpData || !from_our_replay(t, sender)) return FALSE;
      SessionStoppedMsg m;
      std::memcpy(&m, cd.lpData, sizeof m);
      feed(t, SessionStopped{m.reason, m.pid});
      return TRUE;
    }
    case kCopyReplaySaved: {
      if (cd.cbData != sizeof(RecordResultMsg) || !cd.lpData || !from_our_replay(t, sender)) return FALSE;
      ReplaySaved r{};
      std::memcpy(&r.msg, cd.lpData, sizeof r.msg);
      r.msg.path[MAX_PATH - 1] = L'\0';
      if (!result_path_ok(r.msg.path)) return FALSE;  // the path ends up on explorer.exe's command line
      KillTimer(t.msg_wnd, kReplaySaveTimerId);  // the save ended
      feed(t, r);
      return TRUE;
    }
    case kCopyExported: {
      if (cd.cbData != sizeof(RecordResultMsg) || !cd.lpData || !from_own_program(sender)) return FALSE;
      RecordResultMsg m;
      std::memcpy(&m, cd.lpData, sizeof m);
      m.path[MAX_PATH - 1] = L'\0';
      if (!result_path_ok(m.path)) return FALSE;  // the path ends up on explorer.exe's command line
      if (m.ok) show_balloon(t, saved_title(), saved_body({m.path, m.duration_ms, m.bytes, 0, m.out_w, m.out_h, m.fps}), m.path);
      else show_balloon(t, export_failed_title(), export_failed_body(ExportFailure(m.warnings)), failure_log_path());
      return TRUE;
    }
    case kCopyCommand: {
      if (cd.cbData != sizeof(uint32_t) || !cd.lpData || t.quitting || !from_own_program(sender)) return FALSE;
      uint32_t command;
      std::memcpy(&command, cd.lpData, sizeof command);
      const auto e = command_event(command);
      if (!e) return FALSE;
      feed(t, *e);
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
      } else if (id == kMarkHotkeyId) {
        feed(*t, MarkHotkey{});
      } else if (id == kSaveReplayHotkeyId) {
        feed(*t, SaveReplayHotkey{});
      } else if (id >= 1 && id < kStopHotkeyId) {
        feed(*t, CaptureHotkey{static_cast<HotkeyAction>(id - 1)});
      }
      return 0;
    }
    case WM_TIMER:
      if (wp == kPollTimerId) {
        poll_game(*t);
      } else if (wp == kDesktopRetryTimerId) {
        feed(*t, DesktopRetry{});
      } else if (wp == kReplayStopTimerId) {
        KillTimer(hwnd, kReplayStopTimerId);  // one shot
        feed(*t, ReplayStopTimeout{});
      } else if (wp == kReplaySaveTimerId) {
        KillTimer(hwnd, kReplaySaveTimerId);  // one shot
        feed(*t, ReplaySaveTimeout{});
      }
      return 0;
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
    case WM_JAVIL_QUERY_STATE: {
      CaptureState s = t->ctl.capture_state();
      if (s.recording) s.seconds = int((GetTickCount64() - t->recording_from) / 1000);
      if (t->quitting) s = {};  // takes no commands any more
      return pack_state(s);
    }
    case WM_JAVIL_QUERY_GAME:  // Settings shows its title
      return t->game ? LRESULT(t->game_pid) : 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// kShellClass (hidden top-level): TaskbarCreated, the notify icon's callback, and the broadcasts a desktop replay retries on.
LRESULT CALLBACK shell_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Tray* t = g_tray;
  if (!t) return DefWindowProcW(hwnd, msg, wp, lp);
  if (t->taskbar_created && msg == t->taskbar_created) {  // Explorer (re)started: the icon is gone
    add_icon(*t);
    tell_tracks_notice(*t);
    return 0;
  }
  switch (msg) {
    case WM_DISPLAYCHANGE:  // top-level windows only: a monitor came or went, or the screen woke
      feed(*t, DesktopRetry{});
      return 0;
    case WM_WTSSESSION_CHANGE:
      if (wp == WTS_SESSION_UNLOCK) feed(*t, DesktopRetry{});
      return 0;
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
  if (t.shell_wnd) WTSRegisterSessionNotification(t.shell_wnd, NOTIFY_FOR_THIS_SESSION);  // unlock retries a desktop replay
  return t.msg_wnd && t.shell_wnd;
}

// Blocks in MsgWaitForMultipleObjectsEx on the child process handles, the tracked game and the message queue; no
// threads. Timers (the game poll while replay is on, the replay's stop deadline) arrive as messages. While quitting
// it also wakes at quit_deadline.
int message_loop(Tray& t) {
  enum class Waited { Game, Replay, Recorder, Settings, Gif };
  for (;;) {
    if (t.quitting && !t.recorder && !t.replay) return 0;  // both finalized, sent their results and exited
    DWORD timeout = INFINITE;
    if (t.quitting) {
      const ULONGLONG now = GetTickCount64();
      if (now >= t.quit_deadline) return 0;  // a recorder still saves on its own; run_tray kills a replay
      timeout = DWORD(t.quit_deadline - now);
    }
    // The game comes before the replay: the child exits when the game does, and with both signalled the game's
    // exit must be seen first (else the child's exit reads as a failure).
    HANDLE handles[5];
    Waited what[5];
    DWORD n = 0;
    const auto add = [&](HANDLE h, Waited w) {
      if (!h) return;
      handles[n] = h;
      what[n++] = w;
    };
    add(t.game, Waited::Game);
    add(t.replay, Waited::Replay);
    add(t.recorder, Waited::Recorder);
    add(t.settings_proc, Waited::Settings);
    add(t.gif, Waited::Gif);

    DWORD r = MsgWaitForMultipleObjectsEx(n, handles, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (r == WAIT_TIMEOUT) continue;  // only while quitting: the top of the loop gives up
    if (r < WAIT_OBJECT_0 + n) {
      DWORD i = r - WAIT_OBJECT_0;
      // A recorder or replay that crashed, or gave up before it could say why, wrote no javil.log line of its own:
      // its exit code is the clue. Any recorder exit but 0 (saved or cancelled); a replay's own exits are 0 to 7, and
      // 1 is also the tray ending it.
      DWORD code = 0;
      if (GetExitCodeProcess(handles[i], &code) &&
          ((what[i] == Waited::Recorder && code != 0) || (what[i] == Waited::Replay && code > 7))) {
        wchar_t line[96];
        swprintf_s(line, L"%ls: the process ended with exit code 0x%08lX",
                   what[i] == Waited::Recorder ? L"recording" : L"replay", static_cast<unsigned long>(code));
        log_failure(line);
      }
      CloseHandle(handles[i]);  // drop it from the wait set before anything else
      switch (what[i]) {
        case Waited::Game:
          t.game = nullptr;  // closed above
          drop_game(t);
          break;
        case Waited::Replay:
          t.replay = nullptr;  // closed above
          let_go_of_replay(t);
          if (t.replay_killed) delete_killed_parts(t);
          empty_buffer(default_buffer_dir());  // ring files only; the child no longer holds them
          feed(t, ReplayExited{});
          break;
        case Waited::Recorder:
          t.recorder = nullptr;
          feed(t, RecorderExited{});
          break;
        case Waited::Settings:
          t.settings_proc = nullptr;
          feed(t, SettingsExited{});
          break;
        case Waited::Gif:
          t.gif = nullptr;
          feed(t, GifExited{});
          break;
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
  migrate_track_layout(ini);  // not without a file
  t.settings = load_settings(ini);
  t.header_line = next_header_line(panel::load_header_line(ini), std::random_device{}());
  t.symbol = next_symbol(panel::load_symbol(ini), std::random_device{}());
  panel::save_symbol(ini, t.symbol);  // also when Settings never opens, so the next run shows another
  g_tray = &t;
  int code = 1;
  if (create_windows(t)) {
    t.taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    t.icon = make_tray_icon(t.settings.theme, false, GetDpiForSystem());
    add_icon(t);
    bind_hotkeys(t, false);
    warn_taken_keys(t);
    tell_tracks_notice(t);
    refresh_autostart();
    if (first_run && t.icon_added) {
      // Once: the icon is easy to miss under the hidden icons arrow. Writing the defaults makes the next start a
      // normal one.
      show_balloon(t, first_run_title(), first_run_body(t.settings.hotkeys[size_t(HotkeyAction::Region)]), L"");
      save_settings(ini, t.settings);
    }
    empty_buffer(default_buffer_dir());  // a crash's leftovers
    // A replay save killed mid-way (stop timeout, save timeout or the quit deadline) leaves its .part behind.
    if (!t.settings.save_dir.empty()) delete_replay_parts(t.settings.save_dir);
    delete_replay_parts(default_save_dir());
    t.spawn_settings = t.settings;
    feed(t, ReplaySettingChanged{t.settings.replay, t.settings.replay_mode});  // the controller starts with replay off
    set_polling(t, t.settings.replay);
    // By hand (and no SKIP INTRO): the intro, then Settings.
    if (startup_shows_intro(autostart, t.settings.skip_intro)) feed(t, StartupIntro{});
    code = message_loop(t);

    set_polling(t, false);
    if (t.shell_wnd) WTSUnRegisterSessionNotification(t.shell_wnd);
    KillTimer(t.msg_wnd, kDesktopRetryTimerId);
    KillTimer(t.msg_wnd, kReplayStopTimerId);
    KillTimer(t.msg_wnd, kReplaySaveTimerId);
    NOTIFYICONDATAW nid = icon_data(t);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    t.held = rebind_hotkeys(t.held, {}, false, false, hotkey_ops(t));  // release everything
    sync_key_hook(t);
  }
  if (t.replay) {  // past the quit deadline (a long save) or a failed wait: our own child only
    TerminateProcess(t.replay, 1);
    WaitForSingleObject(t.replay, 2000);  // it holds the ring files until it is gone
    delete_killed_parts(t);
    CloseHandle(t.replay);
    t.replay = nullptr;
  }
  empty_buffer(default_buffer_dir());
  if (t.game) CloseHandle(t.game);
  if (t.gif) CloseHandle(t.gif);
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
