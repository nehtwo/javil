#pragma once
// The Settings window's layout in design px (100% scaling); the window multiplies every edge by its DPI scale.
// Text is Departure Mono at 11 px: 7 px a character, 14 px a line.
#include <array>
#include <cstddef>
#include <vector>

#include "core/hotkey.h"
#include "core/resolution.h"
#include "core/settings.h"
#include "core/theme.h"

namespace javil::panel {

inline constexpr int kW = 804, kH = 676;
inline constexpr int kHeaderBottom = 48;  // the strip above the first rule drags the window
inline constexpr int kFocusMargin = 2;    // the focus outline paints up to 2 px outside a rect
inline constexpr int kReplayRows = 5;     // game list rows shown; more scroll
inline constexpr int kPopupRow = 16;

// Characters that fit: device names, the program button, the save path, a game's name, a key, the running
// game's title.
inline constexpr size_t kDeviceChars = 20, kPickerChars = 24, kPathChars = 24, kGameNameChars = 18, kKeyChars = 18,
                        kPlayingChars = 41;

int text_w(size_t chars);

enum class Page { Capture, ReplayKeys };

struct StepperRects {  // < NAME >
  RectI all, prev, name, next;
};
struct GameRowRects {  // the row, its game's name, where it was found, and X
  RectI row, name, source, remove;
};

// The rects of the page that is not shown are empty.
struct Layout {
  // Both pages
  RectI header;  // drags the window
  RectI wordmark, tagline, theme_name, close;
  std::array<RectI, 2> pages{};
  std::array<RectI, size_t(kThemeCount - 1)> theme{};  // the themes not chosen, in theme_in_order order, while open
  // The chosen theme's arch and an arrow: one button that opens and closes the picker and never moves. The name
  // (theme_name) shows only while open, before the other arches.
  RectI theme_shown, theme_arrow, theme_button;
  RectI screen, stage, saved;
  RectI playing_head, playing, no_game;  // the running game's title, at twice the usual size, or that there is none
  RectI ro_fps, mic_level, meter, replay_kept, replay_bar, mic_message;
  std::array<RectI, 3> ro_row{};    // PICTURE, BITRATE, A MINUTE
  std::array<RectI, 5> ro_state{};  // MIC, APP SOUND, SYSTEM, WEBCAM, REPLAY
  std::array<RectI, 5> ro_more{};   // ON DISK, MODE, SAVE; FILE, ENCODER
  std::vector<RectI> rules;  // 1 px lines

  // CAPTURE
  RectI recording_head, res_label, fps_label, bitrate_label, bitrate, bitrate_band, drawing, encoder_label;
  StepperRects res;
  std::vector<RectI> fps;
  std::array<RectI, 2> encoder{};
  RectI audio_head, mic, mic_test, noise, listen, app_sound, picker, sys_sound, separate;
  StepperRects mic_device;
  RectI camera_head, camera, camera_test, camera_res_label, camera_aspect_label, camera_size_label, camera_on_screen;
  StepperRects camera_device, camera_res, camera_pos;
  std::array<RectI, 3> camera_aspect{}, camera_size{};
  RectI general_head, save_label, change, save_path, autostart, skip_intro, sounds_head;
  std::array<RectI, kSoundSliderCount> sound_label{}, sound{}, sound_value{};

  // REPLAY + KEYS
  RectI replay_head, replay, replay_minutes_label, replay_slider, replay_mode_label, replay_mic, replay_camera,
      replay_estimate;
  std::array<RectI, 4> replay_minutes{};
  std::array<RectI, 3> replay_mode{};
  RectI games_head, replay_list, replay_note, replay_refresh, replay_add;
  std::array<GameRowRects, kReplayRows> replay_rows{};
  RectI keys_head, key_message;
  std::array<RectI, kHotkeyActionCount> key_label{}, key_box{};
};

// fps_values: the frame rates offered, in order. key_chars: the length of each key's text.
Layout layout(Page page, const std::vector<int>& fps_values, const std::array<size_t, kHotkeyActionCount>& key_chars);

// The window's scale: the monitor's, or less where the window would be wider than the work area. It scrolls when it is
// too tall, but never sideways.
float fit_scale(float dpi_scale, int work_w);

struct Popup {
  RectI rect;
  int rows = 0;  // rows that fit
};
// A list under its button, or over it when there is more room there: kPopupRow a row inside a 1 px border, as wide as
// the widest row needs, kept inside the window's frame.
Popup list_popup_under(const Layout& l, RectI button, int rows, size_t widest_chars);
// The corner list: a 240 x 135 preview of the corners, then 4 rows.
Popup position_popup(const Layout& l);
// The webcam TEST: a 240 px wide preview at the aspect, then a 16 px status line.
RectI camera_test_popup(const Layout& l, CameraAspect a);

}  // namespace javil::panel
