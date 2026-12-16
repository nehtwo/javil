#pragma once
// The webcam on screen while recording, recorder process only: a topmost window over exactly the rectangle the camera
// is drawn into in the video, showing the newest frame. Excluded from screen capture (one that cannot be is never
// shown), so the video never holds the camera twice; transparent to the mouse, so clicks reach the app underneath.
#include <windows.h>

#include <memory>

#include "core/picker_logic.h"  // CaptureTarget
#include "core/settings.h"

namespace javil {

class Camera;

class CameraWindow {
 public:
  CameraWindow();
  ~CameraWindow();  // destroys
  CameraWindow(const CameraWindow&) = delete;
  CameraWindow& operator=(const CameraWindow&) = delete;

  // Creates the window, hidden: topmost, layered (alpha 255), WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
  // WS_EX_TOOLWINDOW, excluded from capture. Placed at camera_rect(target size, ...) offset by the target's origin; in
  // window mode at the window's client area (captured_window_rect), re-placed on each 33 ms tick. `cam` must outlive it.
  // COM (STA) must be initialised on this thread (it draws with Gfx).
  void create(const CaptureTarget& t, const Settings& s, const Camera& cam);
  // Starts the 33 ms tick. The window appears with the camera's first frame, and hides for good once the camera
  // fails; it is also hidden while the rectangle is empty or the recorded window is minimised or gone.
  void show();
  void destroy();  // safe twice

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
