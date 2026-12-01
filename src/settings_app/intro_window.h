#pragma once
// The start-up intro window (javil.exe --settings --intro): the dithered Annunciation with the Javil wordmark,
// Gabriel's words and an unrolling scroll. It runs in the settings process before the Settings window opens.
#include <cstdint>
#include <string>

#include "core/theme.h"

namespace javil {

enum class IntroResult { OpenSettings, Quit };

// Runs the intro until the scroll's zoom has finished or it is skipped (Esc): OpenSettings; closed (Alt+F4):
// Quit. The caller owns COM (STA).
IntroResult run_intro();

// --render-intro: one frame at `ms` after opening, for a 1920 x 1040 work area at `scale`. `hover` 0..1;
// `zoom_ms` >= 0 renders that far into the zoom after a click; `quote` picks the quote. Caller owns COM (STA).
bool render_intro_png(const std::wstring& path, ThemeId theme, float scale, int64_t ms, float hover, int64_t zoom_ms,
                      int quote);

}  // namespace javil
