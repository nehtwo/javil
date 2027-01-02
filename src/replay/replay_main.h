#pragma once
// The instant replay process (javil.exe --replay <pid>): captures a game's window into the replay ring until the game
// exits or the tray stops it, and saves the last minutes on WM_JAVIL_SAVE_REPLAY. Child process only (d3d11, mfplat
// and the WinRT DLLs are delay-loaded and never touched by the tray).
#include <cstdint>
#include <optional>
#include <string>

#include "core/settings.h"  // ReplayMode

namespace javil {

// The tray's child. Opens the game with SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION only, captures its largest
// visible top-level window, keeps the buffer in %LOCALAPPDATA%\javil\replay\ and reports to the tray (kCopyReplay*).
// With DESKTOP (and pid 0) there is no game: the main monitor is captured with all system sound, and a lost monitor
// is re-opened as the main monitor (or, when it is gone or its size changed, the replay ends as monitor-changed and the tray starts a new one). The buffer is deleted on every way out. Initialises COM (STA) itself; returns the exit code (0: ran and stopped).
// AUTO (pid 0) starts as DESKTOP, and films the window of the game the tray names with WM_JAVIL_REPLAY_TARGET (0: the
// main monitor again) in the same replay, reporting kReplayAutoGame / kReplayAutoDesktop. It never opens the game
// beyond a SYNCHRONIZE liveness check.
// With RECORD WHOLE SESSION the game's file is finished after everything else is let go of and kReplayFinishing is sent.
// `no_session_pid`: a game that gets no session until it has closed.
int run_replay(uint32_t pid, ReplayMode mode = ReplayMode::Games, uint32_t no_session_pid = 0);

// Headless check: the same capture and save, without a tray. The buffer goes in `buffer` (only the ring's own files
// in it are ever deleted), and after `save_after` seconds the last `minutes` are saved to `out`, then it stops.
struct ReplayTestArgs {
  uint32_t pid = 0;  // GAMES: the game; AUTO: the game `game_at` names (0: none); DESKTOP: 0
  ReplayMode mode = ReplayMode::Games;  // DESKTOP: the main monitor instead of a game; AUTO: both by turns
  std::optional<size_t> monitor;  // desktop: this monitor instead of the main one
  double game_at = -1;     // AUTO: after this many seconds, as if the tray named `pid` (< 0: never)
  double desktop_at = -1;  // AUTO: after this many seconds, as if the tray named no game (< 0: never)
  int minutes = 0;  // 1-60
  std::wstring buffer;
  double save_after = 0;  // seconds
  std::wstring out;       // the clip; empty: the save folder in `settings`, or its game's folder in there
  std::wstring settings;  // the settings file to read; empty: settings.ini
  std::wstring sessions_root;  // GAMES and AUTO: record the whole session too, in this folder; empty: don't
  uint32_t exclude_pid = 0;  // desktop and AUTO: this process's sounds (and its children's) are left out, as the tray's are
};
// Returns `saved=<path> ms=<n> bytes=<n>` (rc 0) or `failed state=<n> hr=<hex>` (rc 3): state is a kReplay* value,
// or 0 when the replay ran and the save itself failed.
std::wstring run_replay_test(const ReplayTestArgs& args, int& rc);

}  // namespace javil
