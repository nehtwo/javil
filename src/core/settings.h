#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/hotkey.h"
#include "core/sounds.h"
#include "core/theme.h"

namespace javil {

enum class ResolutionCap { Original, P2160, P1440, P1080, P720, P480 };

// Video bitrate in Mbps: 5 to 100 in steps of 5.
inline constexpr int kBitrateMinMbps = 5, kBitrateMaxMbps = 100, kBitrateStepMbps = 5, kBitrateDefaultMbps = 15;

// The H.264 encoder. Gpu: the graphics card's hardware encoder (NVENC, AMF or Quick Sync), falling back to the
// Windows software encoder when it refuses. Cpu: the software encoder only, on the processor.
enum class VideoEncoder { Gpu, Cpu };

// Webcam overlay shape (width:height), size (share of the content height) and which corner it sits in.
enum class CameraAspect { Wide, Standard, Square };  // 16:9, 4:3, 1:1
enum class CameraSize { Small, Medium, Large };
// What instant replay films: a recognised game, the main monitor, or both by turns (AUTO).
enum class ReplayMode : uint8_t { Games, Desktop, Auto };
inline bool replay_films_screen(ReplayMode m) { return m != ReplayMode::Games; }     // no game needed to start
inline bool replay_follows_games(ReplayMode m) { return m != ReplayMode::Desktop; }  // watches for the front game
enum class CameraCorner { TopLeft, TopRight, BottomLeft, BottomRight };

// The most programs APPLICATION SOUND records at once, and the entry that means "the recorded window's app". It is
// '*' because no file name can hold one.
inline constexpr size_t kMaxAppExes = 8;
inline constexpr wchar_t kRecordedWindowApp[] = L"*";

struct Settings {
  ResolutionCap resolution = ResolutionCap::Original;
  int fps = 60;
  int bitrate_mbps = kBitrateDefaultMbps;  // 5-100, multiples of 5; the video bitrate recordings and replay encode at
  VideoEncoder encoder = VideoEncoder::Gpu;
  std::wstring mic_device;  // empty: the Windows default microphone
  bool mic = false, app_sound = false, system_sound = false;
  bool noise_suppression = false;  // the microphone goes through a noise filter, in recordings and replays
  bool separate_tracks = true;  // recordings and replays carry the mix as track 1, then one track per sound source
  // APPLICATION SOUND: the programs whose sound is recorded, lower-case exe file names, at most kMaxAppExes. The entry
  // kRecordedWindowApp stands for the recorded window's own app. Empty: no programs (APPLICATION SOUND is off).
  std::vector<std::wstring> app_exes{kRecordedWindowApp};
  std::array<Hotkey, kHotkeyActionCount> hotkeys{};
  ThemeId theme = ThemeId::Monochrome;
  std::wstring save_dir;  // empty: the default folder
  bool start_with_windows = false;
  bool keep_copied_shots = false;  // COPY in the screenshot editor also leaves the picture in Screenshots
  bool skip_intro = false;  // a manual start behaves like the start at sign-in: no intro, no Settings window
  // Volume of each action sound, 0-100 in steps of 10; 0 is off. GIF covers both the start and the end sound.
  int sound_record_start = 60, sound_record_stop = 60, sound_replay_saved = 60, sound_screenshot = 60, sound_gif = 60;
  bool drawing = true;  // drawing while recording as a whole: [ DRAW ], the DRAW key, the overlay and the marks
  bool camera = false;
  std::wstring camera_device, camera_name;  // empty device: the first camera found
  int camera_w = 1280, camera_h = 720;      // wanted capture size, each 16..8192
  CameraAspect camera_aspect = CameraAspect::Wide;
  CameraSize camera_size = CameraSize::Medium;
  CameraCorner camera_corner = CameraCorner::BottomRight;
  bool camera_on_screen = true;  // shown over the recorded screen (off: only in the video)
  bool replay = false;           // instant replay: keep the last minutes of a recognised game
  int replay_minutes = 10;       // 1-60
  bool replay_mic = false;
  ReplayMode replay_mode = ReplayMode::Games;  // a recognised game, the main monitor, or both by turns
  bool sessions = false;  // RECORD WHOLE SESSION: each game's whole session as a file too
  int sessions_gb = 50;   // the space all of them may use, 10-500 in steps of 10
  bool replay_camera = false;  // the webcam in replays too: the camera_* settings, never the on-screen preview
  std::vector<std::wstring> replay_games, replay_excluded;  // full exe paths added by hand; full exe paths never recorded
};

Settings default_settings();
// "original", "2160", "1440", "1080", "720", "480" (the ini's resolution values).
std::optional<ResolutionCap> resolution_from_key(std::wstring_view key);
// The settings window's sound sliders, in order: RECORD START, RECORD STOP, REPLAY SAVED, SCREENSHOT, GIF.
inline constexpr int kSoundSliderCount = 5;
inline constexpr int kSoundSliderReplaySaved = 2;
int& sound_slider_volume(Settings& s, int slider);
// One slider's volume as it is in the ini now (a process that is already running asks again when it plays, so a change
// needs no restart); `fallback` when the key is missing or unreadable.
int read_sound_volume(const std::wstring& ini_path, int slider, int fallback);
// USE UP TO as it is in the ini now: a replay asks again at every check.
int read_sessions_gb(const std::wstring& ini_path, int fallback);
Sound sound_slider_sound(int slider);  // the sound a slider previews (GIF: the start sound)
// The volume (0-100) set for a sound.
int sound_volume_for(const Settings& s, Sound sound);
// Within 0..100 and the nearest multiple of 10.
int clamp_sound_volume(int v);
// The nearest multiple of 5 within 5..100.
int clamp_bitrate_mbps(int mbps);
// The old quality presets as a bitrate: "standard" 15, "high" 25, "max" 40 (old ini files, and --quality).
std::optional<int> bitrate_from_quality_key(std::wstring_view key);
// "gpu", "cpu" (the ini's encoder values).
std::wstring_view encoder_key(VideoEncoder e);
std::optional<VideoEncoder> encoder_from_key(std::wstring_view key);
// "16:9", "4:3", "1:1"; "small", "medium", "large"; "top-left", "top-right", "bottom-left", "bottom-right"
// (the ini's [camera] aspect, size and position values).
std::wstring_view camera_aspect_key(CameraAspect a);
std::optional<CameraAspect> camera_aspect_from_key(std::wstring_view key);
std::wstring_view camera_size_key(CameraSize s);
std::optional<CameraSize> camera_size_from_key(std::wstring_view key);
std::wstring_view camera_corner_key(CameraCorner c);
std::optional<CameraCorner> camera_corner_from_key(std::wstring_view key);
// Missing file or invalid keys fall back to defaults, key by key.
Settings load_settings(const std::wstring& ini_path);
// SEPARATE TRACKS is on by default since it also splits replays. Older versions always wrote it to the file, off, so
// a file from before (no [audio] track_layout) gets it switched on once, here; true then. That also sets a notice for
// the user, which waits in the file until it was shown. No file: nothing to do, false.
bool migrate_track_layout(const std::wstring& ini_path);
bool tracks_notice_waits(const std::wstring& ini_path);
void clear_tracks_notice(const std::wstring& ini_path);
// Reads the lists of added and excluded games again into `s`; true when they changed. No file: nothing is read.
bool refresh_game_lists(const std::wstring& ini_path, Settings& s);
// Creates the parent folder and, if absent, a UTF-16LE file (so the ini API keeps it Unicode) marked as this version's.
bool ensure_settings_file(const std::wstring& ini_path);
// Creates the parent folder; the file is UTF-16LE.
bool save_settings(const std::wstring& ini_path, const Settings& s);
// %APPDATA%\javil\settings.ini
std::wstring settings_path();

// `names` as app_exes holds them: trimmed, lower-case, empty and invalid entries (a path or a character no file name
// can hold, other than the kRecordedWindowApp entry) dropped, duplicates removed, the first kMaxAppExes kept.
std::vector<std::wstring> clean_app_exes(const std::vector<std::wstring>& names);

// Application sound and system sound are mutually exclusive: turning one on turns the other off. Turning application
// sound on with no programs chosen brings back the default choice, the recorded window's app.
void set_app_sound(Settings& s, bool on);
void set_system_sound(Settings& s, bool on);

}  // namespace javil
