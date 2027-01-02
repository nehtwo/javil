#pragma once
// The start-up intro window (javil.exe --settings --intro): a picture of the Annunciation with the Javil wordmark,
// Gabriel's words and a button, or the rare Dust one. It runs in the settings process before the Settings window opens.
#include <cstdint>
#include <string>

#include "core/intro_logic.h"
#include "core/theme.h"

namespace javil {

enum class IntroResult { OpenSettings, Quit };

// Runs the intro, showing `scene`, until it has finished after a click on its button or it is skipped (Esc): OpenSettings; closed (Alt+F4):
// Quit. The caller owns COM (STA).
IntroResult run_intro(IntroScene scene);

// --render-intro: one frame at `ms` after opening, for a 1920 x 1040 work area at `scale`, or one of `work` px. `hover` 0..1;
// `zoom_ms` >= 0 renders that far into the zoom after a click; `quote` picks the quote; `press` 0..1 sinks the
// Dust scene's slab. Caller owns COM (STA).
bool render_intro_png(const std::wstring& path, ThemeId theme, float scale, int64_t ms, float hover, int64_t zoom_ms,
                      int quote, IntroScene scene, float press, Size work);

}  // namespace javil
