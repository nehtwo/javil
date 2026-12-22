#include "core/settings_layout.h"

#include <algorithm>

#include "core/camera_logic.h"
#include "core/theme.h"

namespace javil {
namespace {

constexpr int kGutter = 12;
constexpr int kRow = 20;
constexpr int kKeyPitch = 24;  // key boxes have their own 2 px border, so they sit 4 px apart
constexpr int kCardL = kSettingsBorder + kGutter, kCardR = kSettingsW - kSettingsBorder - kGutter;  // 14, 430
constexpr int kContentL = kCardL + 2 + 8, kContentR = kCardR - 2 - 8;                          // 24, 420
constexpr int kCheckL = kContentL - 4;
constexpr int kPopupRow = 24;  // ListPopup::row_height at scale 1

RectI at(int x, int y, int w, int h = kRow) { return {x, y, x + w, y + h}; }
// "( ) LABEL" or "[ ] LABEL" with the widget's 4 px insets.
int mark_w(size_t label_chars) { return body_text_w(label_chars + 4) + 8; }

// A card titled `title` starting at y, with `content_h` of rows (none when folded); returns the first content row's y.
int card(SettingsCard& c, std::wstring_view title, int y, int content_h, bool open) {
  c.title = title;
  c.open = open;
  c.bar = {kCardL, y, kCardR, y + kRow};
  c.legend = at(kCardL + 8, y, body_text_w(title.size() + 4) + 8);  // "[-] " before the title
  c.frame = {kCardL, y + 9, kCardR, y + 24 + (open ? content_h : 0) + 10};  // 8 px padding under the rows, then the border
  return y + 24;
}

// A folded card has no controls: their rects are empty (and a stale list of frame rates is gone).
void clear_recording(SettingsLayout& l) {
  l.res_label = l.fps_label = l.bitrate_label = l.bitrate = l.bitrate_info = l.drawing = {};
  l.res.fill({});
  l.fps.clear();
}
void clear_audio(SettingsLayout& l) {
  l.mic = l.app_sound = l.picker = l.sys_sound = l.separate = l.mic_device = l.mic_test = l.mic_meter = {};
  l.noise = l.listen = l.listen_status = {};
}
void clear_camera(SettingsLayout& l) {
  l.camera = l.camera_device = l.camera_res_label = l.camera_res = l.camera_test = {};
  l.camera_aspect_label = l.camera_size_label = l.camera_pos_label = l.camera_pos = l.camera_on_screen = {};
  l.camera_aspect.fill({});
  l.camera_size.fill({});
}
void clear_replay(SettingsLayout& l) {
  l.replay = l.replay_minutes_label = l.replay_step_minus = l.replay_step_value = l.replay_step_plus = {};
  l.replay_estimate = l.replay_mic = l.replay_camera = l.replay_games_label = l.replay_add = l.replay_refresh = {};
  l.replay_list = l.replay_list_body = {};
  l.replay_mode_label = {};
  l.replay_mode.fill({});
  l.replay_minutes.fill({});
  l.replay_rows.fill({});
  l.replay_name_chars = 0;
}
void clear_keybinds(SettingsLayout& l) {
  l.key_label.fill({});
  l.key_dots.fill({});
  l.key_box.fill({});
  l.key_message = {};
}
void clear_general(SettingsLayout& l) {
  l.theme_label = l.save_label = l.save_path = l.change = l.autostart = l.skip_intro = {};
  l.theme.fill({});
  l.save_path_chars = 0;
}
void clear_sounds(SettingsLayout& l) {
  l.sound_label.fill({});
  l.sound.fill({});
  l.sound_value.fill({});
}

}  // namespace

int body_text_w(size_t chars) { return int((chars * 42 + 4) / 5); }
int small_text_w(size_t chars) { return int((chars * 36 + 4) / 5); }

SettingsLayout settings_layout(const std::vector<int>& fps_values, size_t picker_label_chars, uint32_t open_cards) {
  SettingsLayout l;
  auto open = [&](int card_id) { return (open_cards & card_bit(card_id)) != 0; };
  l.title = {kSettingsBorder, kSettingsBorder, kSettingsW - kSettingsBorder, kSettingsTitleBottom};
  l.close = {l.title.r - 2 - body_text_w(5) - 8, l.title.t, l.title.r - 2, l.title.b};

  // Header: the Javil wordmark, as in the intro and the banner.
  const int top = kSettingsTitleBottom + kGutter;
  l.header = {kContentL, top, kContentL + 78, top + 31};

  // RECORDING: resolution in three columns over two rows, then the frame rates, then the bitrate slider and its info line.
  int y = card(l.cards[0], L"RECORDING", l.header.b + 12, 6 * kRow, open(kCardRecording));
  const int opts = kContentL + body_text_w(12) + 3;  // after "RESOLUTION  "
  l.res_label = at(kContentL, y, body_text_w(10));
  l.fps_label = at(kContentL, y + 2 * kRow, body_text_w(10));
  int col_x[3] = {opts, 0, 0}, col_w[3] = {0, 0, 0};
  for (int i = 0; i < kResolutionCount; ++i)
    col_w[i % 3] = std::max(col_w[i % 3], mark_w(resolution_label(resolution_at(i)).size()));
  col_x[1] = col_x[0] + col_w[0] + 8;
  col_x[2] = col_x[1] + col_w[1] + 8;
  for (int i = 0; i < kResolutionCount; ++i) {
    l.res[size_t(i)] = at(col_x[i % 3], y + (i / 3) * kRow, mark_w(resolution_label(resolution_at(i)).size()));
  }
  int x = opts;
  for (int f : fps_values) {
    const RectI r = at(x, y + 2 * kRow, mark_w(std::to_wstring(f).size()));
    l.fps.push_back(r);
    x = r.r + 8;
  }
  l.bitrate_label = at(kContentL, y + 3 * kRow, body_text_w(7));
  l.bitrate = {opts, y + 3 * kRow, kContentR, y + 4 * kRow};
  l.bitrate_info = at(kContentL, y + 4 * kRow, small_text_w(kBitrateInfoChars));
  l.drawing = at(kCheckL, y + 5 * kRow, mark_w(23));  // DRAWING WHILE RECORDING

  if (!open(kCardRecording)) clear_recording(l);

  // AUDIO.
  y = card(l.cards[1], L"AUDIO", l.cards[0].frame.b, 7 * kRow, open(kCardAudio));
  // Checkboxes start 4 px left of the content edge so their text (after the widget's 4 px inset) lines up with the
  // row labels; the picker's "[" lines up with the checkbox label text.
  l.mic = at(kCheckL, y, mark_w(10));                // MICROPHONE
  l.mic_test = at(l.mic.r + 12, y, mark_w(4));        // "[ TEST ]"
  l.mic_meter = {l.mic_test.r + 12, y + 4, kContentR, y + kRow - 4};
  l.mic_device = {kCheckL + 34, y + kRow, kContentR, y + 2 * kRow};
  l.noise = at(kCheckL, y + 2 * kRow, mark_w(17));       // NOISE SUPPRESSION
  l.listen = at(l.noise.r + 12, y + 2 * kRow, mark_w(6));  // "[ LISTEN ]"
  l.listen_status = {l.listen.r + 12, y + 2 * kRow, kContentR, y + 3 * kRow};
  l.app_sound = at(kCheckL, y + 3 * kRow, mark_w(17));   // APPLICATION SOUND
  l.picker = at(kCheckL + 34, y + 4 * kRow, body_text_w(picker_label_chars + 4) + 8);
  l.sys_sound = at(kCheckL, y + 5 * kRow, mark_w(17));  // ALL SYSTEM SOUNDS
  l.separate = at(kCheckL, y + 6 * kRow, mark_w(15));  // SEPARATE TRACKS

  if (!open(kCardAudio)) clear_audio(l);

  // CAMERA.
  y = card(l.cards[2], L"CAMERA", l.cards[1].frame.b, 6 * kRow, open(kCardCamera));
  l.camera = at(kCheckL, y, mark_w(6));  // WEBCAM
  l.camera_device = {opts, y, kContentR, y + kRow};
  l.camera_res_label = at(kContentL, y + kRow, body_text_w(10));
  l.camera_res = at(opts, y + kRow, mark_w(11));  // "1280 x 720"
  l.camera_test = {kContentR - mark_w(4), y + kRow, kContentR, y + 2 * kRow};
  l.camera_aspect_label = at(kContentL, y + 2 * kRow, body_text_w(6));
  l.camera_size_label = at(kContentL, y + 3 * kRow, body_text_w(4));
  int ax = opts, sx = opts;
  for (size_t i = 0; i < 3; ++i) {
    l.camera_aspect[i] = at(ax, y + 2 * kRow, mark_w(camera_aspect_label(CameraAspect(i)).size()));
    ax = l.camera_aspect[i].r + 8;
    l.camera_size[i] = at(sx, y + 3 * kRow, mark_w(camera_size_label(CameraSize(i)).size()));
    sx = l.camera_size[i].r + 8;
  }
  l.camera_pos_label = at(kContentL, y + 4 * kRow, body_text_w(8));
  l.camera_pos = at(opts, y + 4 * kRow, mark_w(12));  // "BOTTOM RIGHT"
  l.camera_on_screen = at(kCheckL, y + 5 * kRow, mark_w(33));  // SHOW ME ON SCREEN WHILE RECORDING

  if (!open(kCardCamera)) clear_camera(l);

  // INSTANT REPLAY.
  y = card(l.cards[3], L"INSTANT REPLAY", l.cards[2].frame.b, 11 * kRow, open(kCardReplay));
  l.replay = at(kCheckL, y, mark_w(14));  // INSTANT REPLAY
  l.replay_minutes_label = at(kContentL, y + kRow, body_text_w(7));
  const size_t minutes_chars[4] = {1, 2, 2, 6};  // 5 10 20 CUSTOM
  x = opts;
  for (size_t i = 0; i < 4; ++i) {
    l.replay_minutes[i] = at(x, y + kRow, mark_w(minutes_chars[i]));
    x = l.replay_minutes[i].r + 8;
  }
  l.replay_step_minus = at(opts, y + 2 * kRow, mark_w(1));  // "[ - ]"
  l.replay_step_value = at(l.replay_step_minus.r + 8, y + 2 * kRow, body_text_w(2));
  l.replay_step_plus = at(l.replay_step_value.r + 8, y + 2 * kRow, mark_w(1));  // "[ + ]"
  l.replay_estimate = at(kContentR - small_text_w(21), y + 2 * kRow, small_text_w(21));  // ABOUT 12.3 GB ON DISK
  l.replay_mic = at(kCheckL, y + 3 * kRow, mark_w(14));                                    // MIC IN REPLAYS
  l.replay_camera = at(kCheckL, y + 4 * kRow, mark_w(17));                                // WEBCAM IN REPLAYS
  l.replay_mode_label = at(kContentL, y + 5 * kRow, body_text_w(4));
  const size_t mode_chars[3] = {5, 7, 4};  // GAMES DESKTOP AUTO
  x = opts;
  for (size_t i = 0; i < 3; ++i) {
    l.replay_mode[i] = at(x, y + 5 * kRow, mark_w(mode_chars[i]));
    x = l.replay_mode[i].r + 8;
  }
  l.replay_games_label = at(kContentL, y + 6 * kRow, body_text_w(5));
  l.replay_add = {kContentR - mark_w(8), y + 6 * kRow, kContentR, y + 7 * kRow};  // "[ ADD GAME ]"
  l.replay_refresh = {l.replay_add.l - 8 - mark_w(7), y + 6 * kRow, l.replay_add.l - 8, y + 7 * kRow};  // "[ REFRESH ]"
  l.replay_list = {kContentL, y + 7 * kRow, kContentR, y + (7 + kReplayListRows) * kRow};
  const int rm_l = kContentR - mark_w(1);  // [ X ]
  const int src_w = body_text_w(10);       // BATTLE.NET
  for (int i = 0; i < kReplayListRows; ++i) {
    const int ry = l.replay_list.t + i * kRow;
    ReplayRowRects& r = l.replay_rows[size_t(i)];
    r.row = {kContentL, ry, kContentR, ry + kRow};
    r.remove = {rm_l, ry, kContentR, ry + kRow};
    r.source = {rm_l - 8 - src_w, ry, rm_l - 8, ry + kRow};
    r.name = {kContentL, ry, r.source.l - 8, ry + kRow};
  }
  l.replay_list_body = {kContentL, l.replay_list.t, rm_l - 4, l.replay_list.b};
  l.replay_name_chars = size_t((l.replay_rows[0].name.w() - 4) * 5 / 42);

  if (!open(kCardReplay)) clear_replay(l);

  // KEYBINDS: label, dotted leader, key box; then one 12 px message line across the card.
  y = card(l.cards[4], L"KEYBINDS", l.cards[3].frame.b, (kHotkeyActionCount - 1) * kKeyPitch + kRow + 4 + 16, open(kCardKeybinds));
  const int box_l = kContentL + body_text_w(kKeyLeaderChars + 1) + 2;
  for (int a = 0; a < kHotkeyActionCount; ++a) {
    const size_t n = action_label(HotkeyAction(a)).size();
    const int ry = y + a * kKeyPitch;
    l.key_label[size_t(a)] = at(kContentL, ry, body_text_w(n));
    l.key_dots[size_t(a)] = {kContentL + body_text_w(n + 1), ry, box_l - 4, ry + kRow};
    l.key_box[size_t(a)] = {box_l, ry, kContentR, ry + kRow};
  }
  const int msg_y = y + (kHotkeyActionCount - 1) * kKeyPitch + kRow + 4;
  l.key_message = {kContentL, msg_y, kContentR, msg_y + 16};

  if (!open(kCardKeybinds)) clear_keybinds(l);

  // GENERAL: theme radios in two columns, save folder, start with Windows.
  y = card(l.cards[5], L"GENERAL", l.cards[4].frame.b, 6 * kRow, open(kCardGeneral));
  const int th = kContentL + body_text_w(8) + 5;  // after "SAVE TO "
  l.theme_label = at(kContentL, y, body_text_w(5));
  int tw[2] = {0, 0};
  for (int i = 0; i < 5; ++i) tw[i % 2] = std::max(tw[i % 2], mark_w(theme_label(ThemeId(i)).size()));
  for (int i = 0; i < 5; ++i) {
    const int cx = (i % 2 == 0) ? th : th + tw[0] + 8;
    l.theme[size_t(i)] = at(cx, y + (i / 2) * kRow, mark_w(theme_label(ThemeId(i)).size()));
  }
  l.save_label = at(kContentL, y + 3 * kRow, body_text_w(7));
  l.change = {kContentR - mark_w(6), y + 3 * kRow, kContentR, y + 4 * kRow};  // "[ CHANGE ]"
  l.save_path = {th, y + 3 * kRow, l.change.l - 8, y + 4 * kRow};
  l.save_path_chars = size_t((l.save_path.w() - 4) * 5 / 42);
  l.autostart = at(kCheckL, y + 4 * kRow, mark_w(18));  // START WITH WINDOWS
  l.skip_intro = at(kCheckL, y + 5 * kRow, mark_w(10));  // SKIP INTRO

  if (!open(kCardGeneral)) clear_general(l);

  // SOUNDS: the label column lines up with the other cards' option column; the value sits at the right edge.
  y = card(l.cards[6], L"SOUNDS", l.cards[5].frame.b, kSoundSliderCount * kRow, open(kCardSounds));
  const size_t kSoundLabelChars[kSoundSliderCount] = {12, 11, 12, 10, 3};
  for (int i = 0; i < kSoundSliderCount; ++i) {
    const int ry = y + i * kRow;
    l.sound_label[size_t(i)] = at(kContentL, ry, body_text_w(kSoundLabelChars[i]));
    l.sound_value[size_t(i)] = {kContentR - body_text_w(3), ry, kContentR, ry + kRow};
    l.sound[size_t(i)] = {opts, ry, l.sound_value[size_t(i)].l - 8, ry + kRow};
  }

  if (!open(kCardSounds)) clear_sounds(l);

  // [ SAVED ] at the bottom right, 12 px bold.
  const int sw = small_text_w(9) + 8;
  l.saved = {kCardR - sw, l.cards[6].frame.b + 8, kCardR, l.cards[6].frame.b + 8 + kRow};

  // The advanced row on the same line, from the cards' left edge; ENCODER's "E" sits under the button's "[".
  l.advanced = at(kCardL, l.saved.t, mark_w(8));  // "[ ADVANCED ]"
  l.encoder_label = at(kCardL + 4, l.saved.t, body_text_w(7));
  l.encoder = at(l.encoder_label.r + 8, l.saved.t, mark_w(kEncoderLabelChars));
  l.height = l.saved.b + 12 + kSettingsBorder;
  return l;
}

std::vector<RectI> settings_controls(const SettingsLayout& l) {
  std::vector<RectI> v(l.res.begin(), l.res.end());
  v.insert(v.end(), l.fps.begin(), l.fps.end());
  v.push_back(l.bitrate);
  v.push_back(l.drawing);
  for (RectI r : {l.mic, l.mic_test, l.mic_device, l.noise, l.listen, l.app_sound, l.picker, l.sys_sound, l.separate}) v.push_back(r);
  for (RectI r : {l.replay, l.replay_mic, l.replay_camera, l.replay_add, l.replay_refresh, l.replay_step_minus,
                  l.replay_step_plus, l.replay_list_body})
    v.push_back(r);
  v.insert(v.end(), l.replay_minutes.begin(), l.replay_minutes.end());
  v.insert(v.end(), l.replay_mode.begin(), l.replay_mode.end());
  for (const ReplayRowRects& r : l.replay_rows) v.push_back(r.remove);
  for (RectI r : {l.camera, l.camera_device, l.camera_res, l.camera_test, l.camera_pos, l.camera_on_screen})
    v.push_back(r);
  v.insert(v.end(), l.camera_aspect.begin(), l.camera_aspect.end());
  v.insert(v.end(), l.camera_size.begin(), l.camera_size.end());
  v.insert(v.end(), l.key_box.begin(), l.key_box.end());
  v.insert(v.end(), l.theme.begin(), l.theme.end());
  for (RectI r : {l.change, l.autostart, l.skip_intro}) v.push_back(r);
  v.insert(v.end(), l.sound.begin(), l.sound.end());
  std::erase_if(v, [](RectI r) { return r.w() <= 0 || r.h() <= 0; });  // folded cards
  return v;
}

namespace {

// Where a popup next to a button goes: under it, else over it, else wherever it has more room, always inside the
// content (below the title strip, above the bottom border). `fixed` is its height without rows, `rows` the rows it
// wants of kPopupRow each. Returns its top and the rows that fit (0 when even the fixed part is cut short, which only
// a tiny window does; the popup is then moved to stay inside).
struct VSlot {
  int t = 0, n = 0;
};
VSlot place_popup(const SettingsLayout& l, RectI button, int fixed, int rows) {
  const int top = kSettingsTitleBottom, bottom = l.height - kSettingsBorder;
  const int below_t = button.b + 4, above_b = button.t - 4;
  // rows that fit on each side; negative when not even the fixed part does
  auto fits = [&](int room) { return room < fixed ? -1 : (room - fixed) / kPopupRow; };
  const int fit_below = fits(bottom - below_t), fit_above = fits(above_b - top);
  VSlot s;
  const bool below = fit_below >= rows || (fit_above < rows && fit_below >= fit_above);
  const int n = std::max(0, std::min(rows, below ? fit_below : fit_above));
  const int h = fixed + n * kPopupRow;
  s.n = n;
  s.t = below ? below_t : above_b - h;
  s.t = std::max(top, std::min(s.t, bottom - h));
  return s;
}

}  // namespace

PopupPlacement list_popup_under(const SettingsLayout& l, RectI button, int rows, size_t widest_chars) {
  const int w = std::min(std::max(button.w(), body_text_w(widest_chars) + 16 + 4), kCardR - kCardL);
  const int left = std::max(kCardL, std::min(button.l, kCardR - w));
  const VSlot s = place_popup(l, button, 4, std::max(rows, 0));
  return {{left, s.t, left + w, s.t + s.n * kPopupRow + 4}, s.n};
}

PopupPlacement encoder_popup(const SettingsLayout& l, int rows, size_t widest_chars) {
  const int w = std::min(std::max(l.encoder.w(), body_text_w(widest_chars) + 16 + 4), kCardR - kCardL);
  const int left = std::max(kCardL, std::min(l.encoder.l, kCardR - w));
  const int b = l.encoder.t - 4;
  const int fit = (b - kSettingsTitleBottom - 4) / kPopupRow;
  const int n = std::clamp(rows, 0, std::max(fit, 0));
  return {{left, b - n * kPopupRow - 4, left + w, b}, n};
}

PopupPlacement position_popup(const SettingsLayout& l) {
  const int w = 240 + 2 * kSettingsBorder, fixed = 2 * kSettingsBorder + 135;
  const int left = std::max(kCardL, std::min(l.camera_pos.l, kCardR - w));
  const VSlot s = place_popup(l, l.camera_pos, fixed, 4);
  return {{left, s.t, left + w, s.t + fixed + s.n * kPopupRow}, s.n};
}

RectI camera_test_popup(const SettingsLayout& l, CameraAspect a) {
  const int ph = a == CameraAspect::Wide ? 135 : a == CameraAspect::Standard ? 180 : 240;
  const int h = 2 * kSettingsBorder + ph + 16;
  const VSlot s = place_popup(l, l.camera_test, h, 0);
  return {kContentR - (240 + 2 * kSettingsBorder), s.t, kContentR, s.t + h};
}

}  // namespace javil
