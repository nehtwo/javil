#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "core/hotkey.h"
#include "core/theme.h"

namespace javil {

enum class ResolutionCap { Original, P2160, P1440, P1080, P720, P480 };

// Video bitrate preset: about 15, 25 and 40 Mbps at 1080p 60 fps (see bitrate_for).
enum class Quality { Standard, High, Max };

// The H.264 encoder. Gpu: the graphics card's hardware encoder (NVENC, AMF or Quick Sync), falling back to the
// Windows software encoder when it refuses. Cpu: the software encoder only, on the processor.
enum class VideoEncoder { Gpu, Cpu };

struct Settings {
  ResolutionCap resolution = ResolutionCap::Original;
  int fps = 60;
  Quality quality = Quality::Standard;
  VideoEncoder encoder = VideoEncoder::Gpu;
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
// "standard", "high", "max" (the ini's quality values, also --quality's).
std::wstring_view quality_key(Quality q);
std::optional<Quality> quality_from_key(std::wstring_view key);
// "gpu", "cpu" (the ini's encoder values).
std::wstring_view encoder_key(VideoEncoder e);
std::optional<VideoEncoder> encoder_from_key(std::wstring_view key);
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
