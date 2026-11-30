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

  // Opens the sources `settings` switches on, each on its own event-driven thread, and starts pushing into mixer()
  // with timeline frame 0 at `qpc_start` (QueryPerformanceCounter units). The app is Settings::app_exe matched to a
  // running process, or `target.pid` when app_exe is empty. A source that cannot open is left out and sets its
  // warning. S_OK when at least one source runs, S_FALSE when none does. Call once.
  HRESULT start(const Settings& settings, const CaptureTarget& target, int64_t qpc_start);
  // Stops and joins every source thread; nothing pushes into mixer() afterwards. Safe to call twice.
  void stop();
  bool running() const;       // at least one source opened
  uint32_t warnings() const;  // Warning bits: MicBlocked, AppNotRunning, AudioFailed
  AudioMixer& mixer();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
