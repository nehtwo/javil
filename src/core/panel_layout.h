#pragma once
// The Settings window's layout in design px (100% scaling); the window multiplies every edge by its DPI scale.
// Text is Departure Mono at 11 px: 7 px a character, 14 px a line.
#include <array>
#include <cstddef>
#include <vector>

#include "core/bar_zoom.h"
#include "core/clip_list.h"
#include "core/hotkey.h"
#include "core/resolution.h"
#include "core/settings.h"
#include "core/theme.h"

namespace javil::panel {

inline constexpr int kW = 804, kH = 676;
inline constexpr int kHeaderBottom = 48;  // the strip above the first rule drags the window
inline constexpr int kFocusMargin = 2;    // the focus outline paints up to 2 px outside a rect
inline constexpr int kReplayRows = 3;     // game list rows shown; more scroll
inline constexpr int kLine = 14;  // a line of text
inline constexpr int kPopupRow = 16;
inline constexpr int kRecentClips = kClipRecentRows, kGridCols = kClipCols, kGridRows = kClipGridRows;
inline constexpr int kGridCells = kGridCols * kGridRows;
inline constexpr int kGroupRows = kClipGroupRows, kTrackRows = 9;  // the clips' games, and a clip's sound tracks

// Characters that fit: device names, the program button, the save path, a game's name, a key, the running
// game's title, a sound track.
inline constexpr size_t kDeviceChars = 20, kPickerChars = 24, kPathChars = 24, kGameNameChars = 18, kKeyChars = 18,
                        kPlayingChars = 25, kTrackChars = 16;

int text_w(size_t chars);

enum class Page { Capture, ReplayKeys, Clips, Shots };

struct StepperRects {  // < NAME >
  RectI all, prev, name, next;
};
struct GameRowRects {  // the row, its game's name, where it was found, and X
  RectI row, name, source, remove;
};

struct ClipRects {  // a clip: where a click counts, its picture and the lines under it (line2 only in the grid)
  RectI all, picture, line1, line2;
};
RectI cell_delete(const ClipRects& c);  // DELETE, over a clip's picture in the grid

// The rects of the pages that are not shown are empty.
struct Layout {
  Size size{kW, kH};  // the window's
  // Every page
  RectI header;  // drags the window
  RectI wordmark, tagline, close;
  std::array<RectI, 4> pages{};
  std::array<RectI, size_t(kThemeCount - 1)> theme{};  // the themes not chosen, in theme_in_order order, while open
  // The chosen theme's arch and an arrow: one button that opens and closes the picker and never moves.
  RectI theme_shown, theme_arrow, theme_button;
  RectI screen, stage;
  RectI playing_head, playing, no_game;  // the running game's title, at twice the usual size, or that there is none
  RectI status, last_clip, save_replay, record;  // on the picture: what the replay does, and the buttons
  std::vector<RectI> rules;  // 1 px lines

  // Right of the stage, on every page that has one
  RectI recent_head, recent_all, all_clips;
  std::array<ClipRects, kRecentClips> recent{};

  // CLIPS, the grid; SCREENSHOTS has the same one, with three groups and KEEP COPIED ONES
  RectI games_list_head, games_list, games_rule, sessions_rule, disk_lines, open_folder, grid_title, grid_range, grid, keep_copied;
  std::array<RectI, kGroupRows> group{};
  std::array<ClipRects, kGridCells> cell{};
  // CLIPS, a clip open
  RectI clip_line, clip_copy, clip_folder, clip_delete, clip_close, video, clip_larger, play, clip_time, seek, keeps, tracks_head;
  std::array<RectI, kTrackRows> track{};
  RectI crop_head, crop_size, size_head, size_bytes, size_slider, size_picture, save_head, save_length, save_tracks,
      save_size, save_clip, save_undo;
  std::array<RectI, 6> crop{};
  std::array<RectI, 3> save_as{};
  std::array<RectI, 2> crop_text{}, size_text{}, save_text{};
  // CAPTURE and REPLAY + KEYS, the last clip open on the picture: the rects above it needs, and its own tools
  StepperRects last_crop, last_size;
  RectI last_crop_label, last_size_label, last_sound;

  // SCREENSHOTS, one open
  RectI shot_line, shot_copy, shot_folder, shot_delete, shot_close, shot;

  // CAPTURE
  RectI recording_head, res_label, fps_label, bitrate_label, bitrate, bitrate_band, drawing, encoder_label;
  StepperRects res;
  std::vector<RectI> fps;
  std::array<RectI, 2> encoder{};
  RectI audio_head, mic, mic_test, noise, listen, app_sound, picker, sys_sound, separate, mic_line,
      mic_bar;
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
  RectI sessions_head, sessions, sessions_label, sessions_slider, sessions_text;
  RectI keys_head, key_message;
  std::array<RectI, kHotkeyActionCount> key_label{}, key_box{};
};

// fps_values: the frame rates offered, in order. key_chars: the length of each key's text.
// open: CLIPS shows a clip, or SCREENSHOTS a picture, not the grid; the other pages show the last clip on the picture.
// large: the open clip fills a window of this size, and is all there is in it (see large_room); {}: it does not.
Layout layout(Page page, const std::vector<int>& fps_values, const std::array<size_t, kHotkeyActionCount>& key_chars,
              bool open = false, Size large = {});
// The window for a large clip: a work area in design px, unless that is smaller than can be laid out.
Size large_room(float scale, int work_w, int work_h);
// LARGER, over the bottom right corner of a clip of this size shown in `video`; {}: not known yet.
RectI larger_icon(RectI video, Size clip);
// The handle on the bar where the kept part begins or ends; `share` of the stretch the bar shows, {} outside it.
RectI trim_handle(const Layout& l, float share, bool end);
// The cross on the bar of a moment that is `share` of that stretch in, {} outside it, and which of them is at x (-1: none).
RectI moment_cross(const Layout& l, float share);
int moment_under(const Layout& l, const std::vector<int64_t>& moments, BarRange shown, int x);
// Under the bar of a clip that zooms: the whole clip, and which part of it the bar shows.
RectI bar_strip(const Layout& l);
RectI bar_strip_part(const Layout& l, BarRange r, int64_t length_ms);
// With every theme's arch open, the tabs move left of them, over the quote.
void make_room_for_themes(Layout& l);
void make_room_for_long(Layout& l, int64_t length_ms);  // the strip under an open clip's bar, and times with hours
void make_room_for_sessions(Layout& l, int row);  // SESSIONS is the groups' visible row `row`: it goes lower, under a line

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
// The same, over its button: the last clip's, which lie over its picture.
Popup list_popup_over(const Layout& l, RectI button, int rows, size_t widest_chars);
// The corner list: a 240 x 135 preview of the corners, then 4 rows.
Popup position_popup(const Layout& l);
// The webcam TEST: a 240 px wide preview at the aspect, then a 16 px status line.
RectI camera_test_popup(const Layout& l, CameraAspect a);

}  // namespace javil::panel
