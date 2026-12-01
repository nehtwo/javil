#pragma once
// javil.exe --shot: freezes the screen, lets the user pick an area (drag), a window (click) or a whole screen
// (Space), then edit it with the toolbar: draw, marker, text, shapes, eraser, undo; save, copy, print, Google,
// share, close.
#include <string>

#include "core/theme.h"

namespace javil {

int run_shot();

// --render-shot: the editor over a made-up screen (1600 x 1000 at `scale`) with sample annotations, the toolbar
// and `tool`'s menu open (draw, marker, text, shape, eraser or none). Caller owns COM (STA).
bool render_shot_png(const std::wstring& path, ThemeId theme, float scale, const std::wstring& tool);

}  // namespace javil
