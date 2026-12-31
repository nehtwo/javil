#pragma once
// The recording's sound, recorder process only: the microphone, the sound of chosen programs (process loopback) and all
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
  // `qpc_start` (QueryPerformanceCounter units). APPLICATION SOUND opens one source for each program in
  // Settings::app_exes that is running (the entry kRecordedWindowApp is `target.pid`); a program that starts later
  // is looked for every 2 s and joins from the timeline position of that moment, and one that ended and starts
  // again is recorded again. Entries that resolve to one process or to one process tree are recorded once, by the
  // topmost process; a source of a program inside that tree is stopped once the parent's source records. Call once.
  // SYSTEM SOUND with `exclude_pid` records every program except that process tree (and follows the default playback
  // device); without it, or where that is not available, it is the default playback endpoint's loopback.
  void open(const Settings& settings, const CaptureTarget& target, int64_t qpc_start, uint32_t exclude_pid = 0);
  // Waits until every source has opened or failed, at most until 6 s after open(); a source still opening then is
  // given up on (AudioFailed). A source that cannot open is left out and sets its warning. S_OK when at least one
  // source runs or a chosen program is still to be waited for, S_FALSE when none does. Call once, after open().
  HRESULT wait_open();
  // Stops and joins every source thread and the late-starter thread, except one still opening (or given up on in
  // wait_open()) or stuck: that one is detached (it shares ownership of its state) so a hung audio stack never
  // blocks. Nothing pushes into mixer()
  // afterwards. Safe to call twice, and before wait_open().
  void stop();
  // An AUTO replay's PROGRAM sound: replaces the source in the SYSTEM slot. Non-zero `include_pid`: that process tree
  // alone (silent when that cannot be opened); 0: back to what open() set up (every program but `exclude_pid`'s
  // tree, or the endpoint loopback). The slot and its track stay; the new source joins from the timeline position of
  // that moment, with silence in between. Never sets a warning, never waits on the audio stack, does nothing for the
  // pid already recorded, without SYSTEM SOUND, or from stop() on. Any thread.
  void set_program(uint32_t include_pid);
  // The sound groups (SEPARATE TRACKS with SYSTEM SOUND, core/sound_groups.h): beside the system sound, every program
  // with a sound session on any playback device is captured alone, into its group's track and not the mix. Programs are
  // looked for when Windows reports a new session and every 2 s. One that cannot be captured is no warning: the mix has
  // its sound. `pid` is the game a replay was told of (it and its children go in Game), 0: none. Before open() or
  // later, any thread; never waits on the audio stack.
  void set_game(uint32_t pid);
  // The sound groups again, before open(): a replay runs for hours, so games added or excluded in Settings meanwhile are
  // read from this settings file when it changes. Without it the lists stay as open() got them.
  void watch_game_lists(const std::wstring& ini);
  uint32_t warnings() const;  // Warning bits: MicBlocked, MicFallback, AudioFailed, and AppNotRunning when no chosen program ran during the recording
  AudioMixer& mixer();

 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;  // shared with the source threads
};

}  // namespace javil
