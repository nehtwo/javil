#pragma once
// Drawing on screen while recording: the editor's tools over the recorded area, on whichever process records (the
// recorder for videos, the GIF editor for GIFs). Two windows on the calling (UI) thread, both excluded from capture:
//  - the overlay: a topmost layered window over the recorded area (in Window mode the window's
//    client area, captured_window_rect, followed on a 33 ms tick). It shows the marks, the item being drawn, the text caret
//    and the eraser's ring. It appears the first time drawing turns on (a recording nobody draws on has no window
//    over it) and stays from then on. Not drawing it is transparent to the mouse and never activates; drawing it
//    takes the mouse and the keyboard over the whole area.
//  - the toolbar: the editor's toolbar (the tools, Undo, CLEAR) and its option menus, on the monitor of the REC bar,
//    shown only while drawing.
// Marks are in the recorded content's pixels (screen minus drawing_origin). Every change hands the sink a new
// immutable snapshot for the recording.
#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "core/annotator.h"     // MarksSnapshot
#include "core/picker_logic.h"  // CaptureTarget
#include "core/theme.h"

namespace javil {

class LiveDraw {
 public:
  using Sink = std::function<void(std::shared_ptr<const MarksSnapshot>)>;

  LiveDraw();
  ~LiveDraw();  // destroys
  LiveDraw(const LiveDraw&) = delete;
  LiveDraw& operator=(const LiveDraw&) = delete;

  // Creates the overlay and toolbar windows, hidden and excluded from capture. False if either cannot be excluded
  // or drawn (then nothing is left behind and drawing is not offered). COM STA on this thread. `ini` is
  // settings.ini ([shot] holds the tool options, shared with the editor).
  bool create(const CaptureTarget& t, ThemeId theme, const std::wstring& ini, Sink sink);
  bool drawing() const;
  // On: the toolbar shows and the overlay takes the mouse and keyboard (the first time in a recording the overlay
  // appears, with the Draw tool; after that the last one). Off: text being typed is committed, the toolbar hides,
  // the overlay is click-through again (the marks stay on screen) and the window that had the keyboard before gets
  // it back, or, if that one is gone, the top window under the area: the overlay never keeps the keyboard.
  void set_drawing(bool on);
  // The colour dialog is open (its modal loop runs): drawing must not be turned off under it.
  bool in_dialog() const;
  // Runs (on this thread) when drawing ends by itself: Esc, or the overlay being closed. Not for set_drawing(false).
  void on_left(std::function<void()> cb);
  // Commits text being typed and sends the last snapshot (before the recording stops). An open colour dialog is
  // cancelled (it closes once the stack unwinds to its loop).
  void finish();
  void destroy();  // safe twice; the object stays usable (so it may run while LiveDraw's own code is on the stack)
  // LiveDraw's code is on this thread's stack (e.g. its colour dialog's modal loop is dispatching): the object must
  // not be deleted or created again until it returns.
  bool in_use() const;
  HWND overlay() const;  // for z-order: the REC bar is raised above it

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace javil
