#pragma once
// The recorder process's picker. Child process only: the overlay uses Gfx (d2d1/dwrite), and HDR detection
// uses dxgi, all delay-loaded and never touched by the tray.
#include <windows.h>

#include <functional>
#include <optional>
#include <vector>

#include "core/picker_logic.h"  // CaptureTarget
#include "core/selection.h"
#include "core/settings.h"

namespace javil {

// In EnumDisplayMonitors order (CaptureTarget::monitors indexes this list). `id` is the HMONITOR. HDR comes from
// IDXGIOutput6 and loads dxgi.dll; query_hdr = false skips it (the picker shows its overlay without it).
std::vector<MonitorInfo> enumerate_monitors(bool query_hdr = true);

// Top-level windows, top of the z-order first. `own` marks javil's windows: this process, any window owned by
// `exclude_owner`, and any window whose class starts with "javil.". The shell's desktop windows are left out.
std::vector<WindowInfo> enumerate_windows(HWND exclude_owner);

// Shows the overlay on every monitor and returns what the user picked; nullopt when cancelled (Esc, Alt+F4, a
// display change, cancel_picker) or when the overlay could not be shown (`failed` is then true: class registration,
// window creation, a window that cannot be excluded from capture, the dimming bitmap or Direct2D failed). COM (STA)
// must be initialised on the calling thread; every overlay window lives on it. `symbol` (core/symbols.h) dims the screen.
std::optional<CaptureTarget> run_picker(CaptureMode initial, const Settings& settings, int symbol, bool& failed);
// Cancels the picker running on this thread (from a message it dispatches, e.g. the tray's Stop); no-op otherwise.
void cancel_picker();

// javil.exe --record <mode>: the picker, then the recording with its border and control bar, then the result to the
// tray (when there is one). Initialises COM (STA) itself; returns the process exit code (0: saved or cancelled).
int run_recorder(CaptureMode initial, int symbol);

// A hidden top-level window (class javil.recorder.endsession; message-only windows never get these messages) that
// turns a sign-out, shutdown or restart during a recording into a stop and a finalized file:
//  - WM_QUERYENDSESSION: ShutdownBlockReasonCreate("Saving recording"), then `on_query` (request the stop); TRUE.
//  - WM_ENDSESSION (TRUE): `on_end`, which stops and finalizes synchronously, then ShutdownBlockReasonDestroy.
// done(): the file is finalized on the normal path; releases a block and makes WM_ENDSESSION a no-op. Without a window
// (creation failed) it does nothing. On the calling thread, which must pump messages.
class EndSessionWindow {
 public:
  EndSessionWindow(std::function<void()> on_query, std::function<void()> on_end);
  ~EndSessionWindow();
  EndSessionWindow(const EndSessionWindow&) = delete;
  EndSessionWindow& operator=(const EndSessionWindow&) = delete;
  void done();
  HWND hwnd() const { return hwnd_; }

 private:
  static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
  void release_block();
  std::function<void()> on_query_, on_end_;
  HWND hwnd_ = nullptr;
  bool blocked_ = false, done_ = false, in_end_ = false;
};

// mfplat.dll and mfreadwrite.dll are in System32. Windows N editions without the Media Feature Pack lack them, and
// the first delay-loaded Media Foundation call would crash the recorder: check before recording.
bool media_foundation_present();

// Debug only (javil.exe --pick --capturable): skip WDA_EXCLUDEFROMCAPTURE so screenshots can show the overlay.
void picker_debug_allow_capture(bool on);

}  // namespace javil
