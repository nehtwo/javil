#pragma once
// The settings window: javil.exe --settings, a short-lived child of the tray process.
#include <optional>
#include <string>
#include <vector>

#include "core/intro_logic.h"
#include "core/theme.h"

namespace javil {

// Runs the window until it closes (initialises COM STA itself). Returns the process exit code. With `intro`, the
// start-up intro plays `scene` first; closing the intro (rather than finishing or skipping it) ends without Settings.
// `line`: the header_line() to show (-1: another than last time).
// `symbol`: the close button (core/symbols.h; -1: another than last time).
int run_settings(bool intro, int line, std::optional<IntroScene> scene, int symbol);

// --render-settings: a page of the window from default settings in `theme`, at `scale`, with fixed content (all four
// frame rates, no live device query). `page`: a panel::Page; `clip_open`: with a clip
// open on CLIPS. `focus`: a control stop shown focused (-1: none). `popup`: a panel::PopupKind
// shown open (0: none). `sample`: made-up games, a clashing key and a running microphone test. `themes`: the theme picker
// open. `art_s`: see View. `fools_ms`: that far into the laugh (-1: no fools). Caller owns COM (STA).
bool render_settings_png(const std::wstring& path, ThemeId theme, float scale, int symbol, int page, int focus, int popup, bool sample,
                         bool themes, bool clip_open, double art_s, int fools_ms, Size large, bool sessions);

// audio_apps.cpp: lower-case exe names of the processes with an active session on the default playback device,
// unique, sorted, without javil.exe. Needs COM on the calling thread.
std::vector<std::wstring> apps_playing_sound();

}  // namespace javil
