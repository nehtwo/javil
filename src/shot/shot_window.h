#pragma once
// javil.exe --shot: freezes the screen, lets the user pick an area (drag), a window (click) or a whole screen
// (Space), then edit it with the toolbar: draw, marker, text, shapes, eraser, undo; save, copy, print, Google,
// share, close.
#include <string>

#include "core/gif_logic.h"
#include "core/resolution.h"
#include "core/theme.h"

namespace javil {

// `symbol` (core/symbols.h) dims what is outside the picked area.
int run_shot(int symbol);
// javil.exe --gif: the same, but the area is recorded first (STOP, the hotkey again or 30 s ends it), then edited as it
// plays: the same tools, a timeline with trim handles, LOW / HIGH, and save / copy / share as a GIF.
int run_gif(int symbol);

// --render-shot: the editor over a made-up screen (1600 x 1000 at `scale`) with sample annotations, the toolbar
// and `tool`'s menu open (draw, marker, text, shape, eraser or none), or `pick`: the picker with the area settled.
// Caller owns COM (STA).
// --record-gif (testing): records `rect` (virtual-desktop px) as a GIF for `seconds` (or until it stops by itself) and
// writes it at quality q, without the editor. Returns `saved=<path> frames=<n> ...` or `failed...`. COM (STA) is the
// caller's.
std::wstring record_gif_file(const std::wstring& path, RectI rect, double seconds, GifQuality q,
                             const std::wstring& settings_ini = {});

// With `gif`, the GIF editor over a made-up recording.
bool render_shot_png(const std::wstring& path, ThemeId theme, float scale, int symbol, const std::wstring& tool, bool gif = false);

}  // namespace javil
