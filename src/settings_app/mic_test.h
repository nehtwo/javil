#pragma once
// The microphone test's capture, Settings process only: the default microphone opened in shared mode on a thread of
// its own, the way the recorder opens it, keeping the loudest sample until the window asks for it.
#include <windows.h>

#include <memory>

namespace javil {

class MicTest {
 public:
  MicTest();
  ~MicTest();  // stops
  MicTest(const MicTest&) = delete;
  MicTest& operator=(const MicTest&) = delete;

  // Stops any test running, then opens the mic on a new thread. Posts `msg` to `hwnd` (wParam the HRESULT, lParam
  // `tag`) once the mic is open or has failed, and again if it fails while running.
  void start(HWND hwnd, UINT msg, LPARAM tag);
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
