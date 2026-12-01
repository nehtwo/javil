#pragma once
// The settings window: javil.exe --settings, a short-lived child of the tray process.
#include <string>
#include <vector>

#include "core/theme.h"

namespace javil {

// Runs the window until it closes (initialises COM STA itself). Returns the process exit code. With `intro`, the
// start-up intro plays first; closing the intro (rather than finishing or skipping it) ends without Settings.
int run_settings(bool intro = false);

// --render-settings: the window's client area from default settings in `theme`, at `scale`, with aliased text and
// fixed content (all four frame rates, the picker's default label, no live audio query). Caller owns COM (STA).
bool render_settings_png(const std::wstring& path, ThemeId theme, float scale);

// audio_apps.cpp: lower-case exe names of the processes with an active session on the default playback device,
// unique, sorted, without javil.exe. Needs COM on the calling thread.
std::vector<std::wstring> apps_playing_sound();

}  // namespace javil
