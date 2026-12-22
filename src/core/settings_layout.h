#pragma once
// Settings window layout in design px (100% scaling); the window multiplies every edge by its DPI scale.
// Text widths assume IBM Plex Mono, whose advance is 0.6 em: 8.4 px a character at 14 px, 7.2 px at 12 px.
#include <array>
#include <string_view>
#include <vector>

#include "core/card_fold.h"
#include "core/hotkey.h"
#include "core/resolution.h"
#include "core/settings.h"
#include "core/settings_model.h"

namespace javil {

inline constexpr int kSettingsW = 444;
// The window's height with every card open: the most it ever needs. Folded cards make it shorter (SettingsLayout::height).
inline constexpr int kSettingsH = 1422;
inline constexpr int kSettingsBorder = 2, kSettingsTitleBottom = 26;  // title strip is y 2..26
inline constexpr int kFocusMargin = 4;                               // the focus outline paints 4 px outside a rect
inline constexpr size_t kPickerLabelChars = 38;                      // longest app picker label
inline constexpr size_t kKeyLeaderChars = 25;                        // key label plus dotted leader

int body_text_w(size_t chars);   // 14 px text, rounded up
int small_text_w(size_t chars);  // 12 px text, rounded up

struct SettingsCard {
  RectI frame;   // 2 px border
  RectI bar;     // the whole title strip across the card: where a click folds it
  RectI legend;  // base-filled "[-] TITLE" / "[+] TITLE" over the top border; clicking it folds the card
  std::wstring_view title;
  bool open = true;  // folded: only the legend bar, and none of the card's controls have a rect
};

// The game list shows this many rows; more scroll.
inline constexpr int kReplayListRows = 4;
struct ReplayRowRects {
  RectI row, name, source, remove;  // the row, its game name, its SOURCE column and [ X ]
};

struct SettingsLayout {
  int height = 0;  // the window's content height: everything down to the bottom row, plus the border
  RectI title, close;
  RectI header;  // the Javil wordmark: Jacquard 24 at one design px per font pixel (78 x 31)
  std::array<SettingsCard, 7> cards{};  // RECORDING, AUDIO, CAMERA, INSTANT REPLAY, KEYBINDS, GENERAL, SOUNDS
  RectI res_label, fps_label;
  std::array<RectI, kResolutionCount> res{};
  std::vector<RectI> fps;
  RectI bitrate_label, bitrate, bitrate_info;  // BITRATE and its slider, then the info line under the slider
  RectI drawing;  // [ ] DRAWING WHILE RECORDING, under the bitrate info line
  RectI mic, app_sound, picker, sys_sound, separate;
  RectI mic_device;           // the chosen microphone, under MICROPHONE
  RectI noise, listen, listen_status;  // NOISE SUPPRESSION, its "[ LISTEN ]" / "[ STOP ]", and what LISTEN is doing
  RectI mic_test, mic_meter;  // "[ TEST ]" / "[ STOP ]" after MICROPHONE, then its level bar (or what went wrong)
  // CAMERA: [ ] WEBCAM and its device; RESOLUTION and [ TEST ]; ASPECT and SIZE radios; POSITION; show-me checkbox.
  RectI camera, camera_device, camera_res_label, camera_res, camera_test;
  RectI camera_aspect_label, camera_size_label, camera_pos_label, camera_pos, camera_on_screen;
  std::array<RectI, 3> camera_aspect{}, camera_size{};
  std::array<RectI, kHotkeyActionCount> key_label{}, key_dots{}, key_box{};
  RectI key_message;
  RectI theme_label;
  std::array<RectI, 5> theme{};
  RectI save_label, save_path, change;
  size_t save_path_chars = 0;  // characters that fit in save_path after its 4 px inset
  RectI autostart, skip_intro;  // START WITH WINDOWS, then SKIP INTRO
  // SOUNDS: one row each for RECORD START, RECORD STOP, REPLAY SAVED, SCREENSHOT and GIF: label, slider, then its value
  // (or OFF).
  std::array<RectI, kSoundSliderCount> sound_label{}, sound{}, sound_value{};
  // INSTANT REPLAY: checkbox; MINUTES and the 5/10/20/CUSTOM radios; the CUSTOM stepper (shown only for CUSTOM) and
  // the disk estimate (always); MIC IN REPLAYS and WEBCAM IN REPLAYS; GAMES, [ REFRESH ], [ ADD GAME ] and a 4 row
  // list (replay_list_body is the list without its [ X ] column).
  RectI replay, replay_minutes_label, replay_step_minus, replay_step_value, replay_step_plus, replay_estimate;
  std::array<RectI, 4> replay_minutes{};
  RectI replay_mode_label;                // MODE ( ) GAMES ( ) DESKTOP ( ) AUTO, the row above the GAMES label
  std::array<RectI, 3> replay_mode{};
  RectI replay_mic, replay_camera, replay_games_label, replay_add, replay_refresh, replay_list, replay_list_body;
  std::array<ReplayRowRects, kReplayListRows> replay_rows{};
  size_t replay_name_chars = 0;  // characters that fit in a game name after its 4 px inset
  RectI saved;
  // Under the cards, left of [ SAVED ]: [ ADVANCED ], which once pressed gives way to ENCODER and its drop-down.
  RectI advanced, encoder_label, encoder;
};

// fps_values: the frame-rate radios in order. picker_label_chars: the app picker label's length, without brackets.
// open_cards: the open cards (card_bit); a folded card keeps its legend and gives its controls empty rects.
SettingsLayout settings_layout(const std::vector<int>& fps_values, size_t picker_label_chars,
                               uint32_t open_cards = kAllCardsOpen);

// Every control in the cards that takes clicks or focus (the slider included), for tests; folded cards have none.
// The advanced row under the cards is not among them.
std::vector<RectI> settings_controls(const SettingsLayout& l);

struct PopupPlacement {
  RectI rect;
  int rows = 0;  // rows that fit
};
// A list under its button (over it when there is no room below): 24 px rows inside a 2 px border, wide enough for the
// widest row, moved left to stay inside the cards and cut to the rows that fit inside the content; the list popup
// scrolls through the rest.
PopupPlacement list_popup_under(const SettingsLayout& l, RectI button, int rows, size_t widest_chars);
// The encoder list over its button: the button is the last row, so the list opens upward, 4 px above it.
PopupPlacement encoder_popup(const SettingsLayout& l, int rows, size_t widest_chars);
// The position list at POSITION: a 2 px border round a 240 x 135 preview of the corners, then 4 rows of 24. Like every
// popup it opens under its button, else over it, and is cut to the rows that fit the content (PopupPlacement::rows).
PopupPlacement position_popup(const SettingsLayout& l);
// The test preview under [ TEST ], its right edge at the content edge: a 2 px border round a 240 px wide preview at
// the aspect, then a 16 px status line; over the button when there is no room below, else kept inside the content.
RectI camera_test_popup(const SettingsLayout& l, CameraAspect a);

}  // namespace javil
