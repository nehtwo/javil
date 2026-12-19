#pragma once
// The instant replay process (javil.exe --replay <pid>): captures a game's window into the replay ring until the game
// exits or the tray stops it, and saves the last minutes on WM_JAVIL_SAVE_REPLAY. Child process only (d3d11, mfplat
// and the WinRT DLLs are delay-loaded and never touched by the tray).
#include <cstdint>
#include <optional>
#include <string>

namespace javil {

// The tray's child. Opens the game with SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION only, captures its largest
// visible top-level window, keeps the buffer in %LOCALAPPDATA%\javil\replay\ and reports to the tray (kCopyReplay*).
// With `desktop` (and pid 0) there is no game: the main monitor is captured with all system sound, and a lost monitor
// is re-opened as the main monitor (or, when it is gone or its size changed, the replay ends as monitor-changed and the tray starts a new one). The buffer is deleted on every way out. Initialises COM (STA) itself; returns the exit code (0: ran and stopped).
int run_replay(uint32_t pid, bool desktop = false);

// Headless check: the same capture and save, without a tray. The buffer goes in `buffer` (only the ring's own files
// in it are ever deleted), and after `save_after` seconds the last `minutes` are saved to `out`, then it stops.
struct ReplayTestArgs {
  uint32_t pid = 0;  // 0 with `desktop`
  bool desktop = false;  // the main monitor instead of a game
  std::optional<size_t> monitor;  // desktop: this monitor instead of the main one
  int minutes = 0;  // 1-60
  std::wstring buffer;
  double save_after = 0;  // seconds
  std::wstring out;
  std::wstring settings;  // the settings file to read; empty: settings.ini
  uint32_t exclude_pid = 0;  // desktop: this process's sounds (and its children's) are left out, as the tray's are
};
// Returns `saved=<path> ms=<n> bytes=<n>` (rc 0) or `failed state=<n> hr=<hex>` (rc 3): state is a kReplay* value,
// or 0 when the replay ran and the save itself failed.
std::wstring run_replay_test(const ReplayTestArgs& args, int& rc);

}  // namespace javil
