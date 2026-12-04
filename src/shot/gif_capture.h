#pragma once
// Records a GIF's frames: the video recorder's capture (Windows.Graphics.Capture into a D3D11 canvas), read back
// kGifCaptureFps times a second, scaled to the GIF's HIGH size and kept in a GifClip. The recording border and the
// REC bar are the video recorder's own (SessionUi), so they never appear in the GIF. With drawing while recording the
// bar offers [ DRAW ], and the marks are drawn into each frame before it is scaled.
#include <windows.h>

#include <memory>
#include <string>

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
  // with the End as wParam. The calling thread must be an STA that pumps messages. `drawing` offers drawing while
  // recording; `ini` is settings.ini (live drawing's tool options in [shot]).
  HRESULT start(const CaptureTarget& target, ThemeId theme, GifClip& clip, HWND notify, UINT done_msg,
                bool drawing = false, const std::wstring& ini = {});
  // Finishes drawing (text being typed goes into the last frames), stops recording and removes the border, the bar
  // and the drawing windows. Safe to call twice, and while in_use() (the object stays).
  void stop();
  // Live drawing's code is on the stack (e.g. its colour dialog's loop delivered the message being handled): the
  // recorder must not be deleted until it returns.
  bool in_use() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
