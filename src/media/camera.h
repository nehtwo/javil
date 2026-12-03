#pragma once
// The webcam: listing cameras and their modes, and reading frames through an asynchronous Media Foundation source
// reader. mf.dll, mfplat.dll and mfreadwrite.dll are delay-loaded and checked for first (N editions lack them), so
// none of this ever throws or loads in the tray. Frames stay in memory only.
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/camera_logic.h"

namespace javil {

struct CameraInfo {
  std::wstring link, name;  // symbolic link (what Settings::camera_device stores), friendly name
};
std::vector<CameraInfo> list_cameras();  // MFEnumDeviceSources, video capture
// Native types; empty if it can't open. Distinct (w, h, fps), in the order the camera offers them.
std::vector<CameraMode> camera_modes(const std::wstring& link);

struct CameraFrame {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // top-down BGRA, alpha 255
  uint64_t seq = 0;          // 1 for the first frame of a start(), then counting up
};

class Camera {
 public:
  Camera() = default;
  ~Camera();  // stops
  Camera(const Camera&) = delete;
  Camera& operator=(const Camera&) = delete;

  // Stops any camera running, then opens `link` (empty or unknown: the first camera) at choose_camera_mode(want) on a
  // thread of its own, reading on MF's worker threads. With `hwnd`, posts `msg` (wParam the HRESULT, lParam `tag`)
  // once streaming (S_OK) or failed, and on a later failure. No camera at all: HRESULT_FROM_WIN32(ERROR_NOT_FOUND).
  void start(const std::wstring& link, int want_w, int want_h, HWND hwnd = nullptr, UINT msg = 0, LPARAM tag = 0);
  // Closes the device (light off) and posts nothing more; safe twice, and while a frame is being delivered. Never
  // waits: an open still in progress closes the device itself when it sees the stop. Media Foundation stays started
  // for the rest of the process once a camera has been started.
  void stop();
  // S_FALSE opening, S_OK streaming, else the failure (also a later stream error, end of stream, a lost device, or no
  // new frame for kCameraStaleMs: HRESULT_FROM_WIN32(ERROR_TIMEOUT)). Never waits on a frame being copied.
  // Before the first start(): S_FALSE. After stop(): what it was when stopped. Any thread, also during stop().
  HRESULT status() const;
  CameraMode mode() const;  // the opened mode; {} until open, and after stop()
  // Copies the newest frame when its seq differs from f.seq; false when there is none (also after stop()).
  bool latest(CameraFrame& f) const;

 private:
  struct Shared;
  class Callback;
  std::shared_ptr<Shared> s_;  // shared with the open thread and the reader's callback
};

}  // namespace javil
