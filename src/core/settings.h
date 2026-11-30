#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "core/hotkey.h"
#include "core/theme.h"

namespace javil {

enum class ResolutionCap { Original, P2160, P1440, P1080, P720, P480 };

struct Settings {
  ResolutionCap resolution = ResolutionCap::Original;
  int fps = 60;
  bool mic = false, app_sound = false, system_sound = false;
  std::wstring app_exe;  // empty: the recorded window's app
  std::array<Hotkey, kHotkeyActionCount> hotkeys{};
  ThemeId theme = ThemeId::Monochrome;
  std::wstring save_dir;  // empty: the default folder
  bool start_with_windows = false, chime = false;
  int chime_volume = 60;  // 0-100
};

Settings default_settings();
// "original", "2160", "1440", "1080", "720", "480" (the ini's resolution values).
std::optional<ResolutionCap> resolution_from_key(std::wstring_view key);
// Missing file or invalid keys fall back to defaults, key by key.
Settings load_settings(const std::wstring& ini_path);
// Creates the parent folder; the file is UTF-16LE.
bool save_settings(const std::wstring& ini_path, const Settings& s);
// %APPDATA%\javil\settings.ini
std::wstring settings_path();

// Application sound and system sound are mutually exclusive: turning one on turns the other off.
void set_app_sound(Settings& s, bool on);
void set_system_sound(Settings& s, bool on);

}  // namespace javil
