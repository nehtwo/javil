#pragma once
#include <windows.h>

#include <string>

#include "core/theme.h"

namespace javil {

// The resident tray process (javil.exe with no arguments). Returns the process exit code.
int run_tray();

// Full path of the running javil.exe.
std::wstring own_exe_path();

// tray_icon.cpp: the theme's logo at the small-icon size for `dpi`. The caller destroys it.
HICON make_tray_icon(ThemeId theme, bool recording, UINT dpi);

// autostart.cpp: HKCU\Software\Microsoft\Windows\CurrentVersion\Run\javil = "<exe path>".
void sync_autostart(bool enabled);
// If the Run value exists, rewrite it to the current exe path (the file may have moved).
void refresh_autostart();

}  // namespace javil
