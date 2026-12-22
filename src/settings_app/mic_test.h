#pragma once
// The microphone test's capture, Settings process only: the chosen microphone (or the Windows default) opened in
// shared mode on a thread of its own, the way the recorder opens it, keeping the loudest sample until the window asks
// for it.
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace javil {

class MicTest {
 public:
  MicTest();
  ~MicTest();  // stops
  MicTest(const MicTest&) = delete;
  MicTest& operator=(const MicTest&) = delete;

  // Stops any test running, then opens the mic `device_id` (Settings::mic_device; empty or not found: the default)
  // on a new thread. Posts `msg` to `hwnd` (wParam the HRESULT, lParam `tag`) once the mic is open or has failed, and
  // again if it fails while running.
  // `keep_frames`: also keeps the first that many stereo frames for take_sample().
  void start(HWND hwnd, UINT msg, LPARAM tag, const std::wstring& device_id, size_t keep_frames = 0);
  // What start() kept so far (48 kHz interleaved stereo), handing it over. Call before stop(), which drops it.
  std::vector<float> take_sample();
  // Signals the thread and waits for it up to 2 s; a thread stuck in the audio stack is left to finish on its own
  // (it shares ownership of its state) and posts nothing more.
  void stop();
  // The loudest sample since the last call (0..1, more if the mic clips), and resets it.
  float take_peak();

 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
  HANDLE thread_ = nullptr;
};

}  // namespace javil
