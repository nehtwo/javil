#pragma once
// Records a GIF's frames: the video recorder's capture (Windows.Graphics.Capture into a D3D11 canvas), read back
// kGifCaptureFps times a second, scaled to the GIF's HIGH size and kept in a GifClip. The recording border and the
// REC bar are the video recorder's own (SessionUi), so they never appear in the GIF.
#include <windows.h>

#include <memory>

#include "core/picker_logic.h"
#include "core/theme.h"
#include "shot/gif_clip.h"

namespace javil {

class GifRecorder {
 public:
  // Why a recording ended.
  enum End : WPARAM { Stopped, TimeUp, Full, SourceGone, Failed };

  GifRecorder();
  ~GifRecorder();
  GifRecorder(const GifRecorder&) = delete;
  GifRecorder& operator=(const GifRecorder&) = delete;

  // Starts recording `target` (Desktop or Window mode) into `clip`, which is reset to the GIF's HIGH size. Shows the
  // border and the REC bar. When the recording ends by itself, or STOP is clicked, `done_msg` is posted to `notify`
  // with the End as wParam. The calling thread must be an STA that pumps messages.
  HRESULT start(const CaptureTarget& target, ThemeId theme, GifClip& clip, HWND notify, UINT done_msg);
  // Stops recording and removes the border and bar. Safe to call twice.
  void stop();

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
