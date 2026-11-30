#pragma once
// The recording's sound, recorder process only: the microphone, one app's sound (process loopback) and all
// system sounds (loopback), captured with WASAPI and mixed on the recording's QPC timeline. mmdevapi.dll is
// delay-loaded and audioses.dll is reached only through COM, so neither loads in the tray.
#include <windows.h>

#include <cstdint>
#include <memory>

#include "core/audio_mix.h"
#include "core/picker_logic.h"  // CaptureTarget
#include "core/settings.h"

namespace javil {

class AudioCapture {
 public:
  AudioCapture();
  ~AudioCapture();
  AudioCapture(const AudioCapture&) = delete;
  AudioCapture& operator=(const AudioCapture&) = delete;

  // Starts opening the sources `settings` switches on, each on its own event-driven thread, and returns at once:
  // the caller sets up video meanwhile. Each source pushes into mixer() as soon as it runs, with timeline frame 0 at
  // `qpc_start` (QueryPerformanceCounter units). The app is Settings::app_exe matched to a running process, or
  // `target.pid` when app_exe is empty. Call once.
  void open(const Settings& settings, const CaptureTarget& target, int64_t qpc_start);
  // Waits until every source has opened or failed, at most until 6 s after open(); a source still opening then is
  // given up on (AudioFailed). A source that cannot open is left out and sets its warning. S_OK when at least one
  // source runs, S_FALSE when none does. Call once, after open().
  HRESULT wait_open();
  // Stops and joins every source thread, except one still opening (or given up on in wait_open()): that one is
  // detached (it shares ownership of its state) so a hung audio stack never blocks. Nothing pushes into mixer()
  // afterwards. Safe to call twice, and before wait_open().
  void stop();
  bool running() const;       // at least one source opened
  uint32_t warnings() const;  // Warning bits: MicBlocked, AppNotRunning, AudioFailed
  AudioMixer& mixer();

 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;  // shared with the source threads
};

}  // namespace javil
