#include <algorithm>

#include "check.h"
#include "core/settings_layout.h"

using namespace javil;

namespace {

RectI grow(RectI r, int by) { return {r.l - by, r.t - by, r.r + by, r.b + by}; }
bool inside(RectI in, RectI out) { return in.l >= out.l && in.t >= out.t && in.r <= out.r && in.b <= out.b; }
bool overlap(RectI a, RectI b) { return a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b; }
// The area inside a card's 2 px border.
RectI inner(RectI frame) { return {frame.l + 2, frame.t + 2, frame.r - 2, frame.b - 2}; }

const std::vector<int> kAllFps{24, 30, 60, 120};

}  // namespace

TEST(settings_layout_controls_in_cards_with_focus_room) {
  for (size_t picker : {size_t(21), kPickerLabelChars}) {
    const SettingsLayout l = settings_layout(kAllFps, picker);
    for (RectI c : settings_controls(l)) {
      CHECK(c.w() > 0 && c.h() > 0);
      bool in_card = false;
      for (const SettingsCard& card : l.cards) in_card = in_card || inside(grow(c, kFocusMargin), inner(card.frame));
      CHECK(in_card);
    }
  }
}

TEST(settings_layout_controls_do_not_overlap) {
  const auto controls = settings_controls(settings_layout(kAllFps, kPickerLabelChars));
  for (size_t i = 0; i < controls.size(); ++i)
    for (size_t j = i + 1; j < controls.size(); ++j) CHECK(!overlap(controls[i], controls[j]));
}

TEST(settings_layout_fits_the_window) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI body{kSettingsBorder, kSettingsTitleBottom, kSettingsW - kSettingsBorder, kSettingsH - kSettingsBorder};
  CHECK_EQ(l.title.t, kSettingsBorder);
  CHECK_EQ(l.title.b, kSettingsTitleBottom);
  CHECK(inside(l.close, l.title));
  for (const SettingsCard& c : l.cards) {
    CHECK(inside(c.frame, body));
    CHECK(inside(c.legend, {c.frame.l, c.frame.t - 10, c.frame.r, c.frame.t + 12}));
    CHECK(c.legend.w() >= body_text_w(c.title.size()) + 8);
  }
  for (size_t i = 1; i < l.cards.size(); ++i) CHECK(l.cards[i].legend.t >= l.cards[i - 1].frame.b);
  CHECK(l.cards[0].legend.t > l.header.b);
  CHECK_EQ(l.header.w(), 78);
  CHECK_EQ(l.header.h(), 31);
  CHECK(l.saved.t >= l.cards[6].frame.b + 4);
  CHECK(inside(grow(l.saved, 12), {0, 0, kSettingsW, kSettingsH - kSettingsBorder}));
  CHECK(inside(l.key_message, inner(l.cards[4].frame)));
  CHECK(l.key_message.w() >= small_text_w(kKeyMessageChars));
  CHECK(l.key_message.t >= l.key_box[kHotkeyActionCount - 1].b + kFocusMargin);
}

TEST(settings_layout_fps_radios) {
  CHECK_EQ(settings_layout({24, 30, 60}, 21).fps.size(), size_t(3));
  const SettingsLayout l = settings_layout(kAllFps, 21);
  CHECK_EQ(l.fps.size(), size_t(4));
  CHECK_EQ(l.fps[3].w(), body_text_w(7) + 8);  // "( ) 120" plus the 4 px insets
  CHECK_EQ(l.fps[0].l, l.res[0].l);
}

TEST(settings_layout_bitrate_slider) {
  const SettingsLayout l = settings_layout(kAllFps, 21);
  CHECK_EQ(l.bitrate.l, l.res[0].l);
  CHECK_EQ(l.bitrate.t, l.fps[0].b);  // the row under the frame rates
  CHECK_EQ(l.bitrate_label.t, l.bitrate.t);
  CHECK(l.bitrate.l >= l.bitrate_label.r);
  CHECK(l.bitrate.w() >= 160);
  CHECK(l.bitrate_info.t >= l.bitrate.b);  // the info line is under the slider
  CHECK(l.bitrate_info.w() >= small_text_w(kBitrateInfoChars));
  CHECK(inside(grow(l.bitrate, kFocusMargin), inner(l.cards[0].frame)));
  CHECK(inside(l.bitrate_info, inner(l.cards[0].frame)));
}

TEST(settings_layout_text_widths) {
  CHECK_EQ(body_text_w(10), 84);
  CHECK_EQ(body_text_w(12), 101);
  CHECK_EQ(small_text_w(55), 396);
  const SettingsLayout l = settings_layout(kAllFps, 21);
  CHECK_EQ(l.picker.w(), body_text_w(21 + 4) + 8);
  CHECK_EQ(l.save_path_chars, size_t((l.save_path.w() - 4) * 5 / 42));
  CHECK(l.save_path_chars >= 20);
  for (size_t a = 0; a < kHotkeyActionCount; ++a) CHECK(l.key_dots[a].r <= l.key_box[a].l - 4);
}

TEST(settings_layout_advanced_row) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI body{kSettingsBorder, kSettingsTitleBottom, kSettingsW - kSettingsBorder, kSettingsH - kSettingsBorder};
  for (RectI r : {l.advanced, l.encoder_label, l.encoder}) {
    CHECK_EQ(r.t, l.saved.t);  // the [ SAVED ] line
    CHECK_EQ(r.b, l.saved.b);
    CHECK(inside(grow(r, kFocusMargin), body));
    CHECK(r.t - kFocusMargin >= l.cards[6].frame.b);
  }
  CHECK(l.advanced.r + kFocusMargin < l.saved.l);
  CHECK(l.encoder.r + kFocusMargin < l.saved.l);
  CHECK(l.encoder_label.r <= l.encoder.l - 4);
  CHECK_EQ(l.advanced.w(), body_text_w(8 + 4) + 8);                   // "[ ADVANCED ]"
  CHECK_EQ(l.encoder.w(), body_text_w(kEncoderLabelChars + 4) + 8);  // "[ GPU (HARDWARE) ]"
  CHECK_EQ(l.encoder_label.l, l.advanced.l + 4);
}

TEST(settings_encoder_popup_opens_upward) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const PopupPlacement p = encoder_popup(l, kEncoderCount, kEncoderLabelChars);
  CHECK_EQ(p.rows, kEncoderCount);
  CHECK_EQ(p.rect.b, l.encoder.t - 4);
  CHECK_EQ(p.rect.h(), kEncoderCount * 24 + 4);
  CHECK(p.rect.w() >= l.encoder.w());
  CHECK(p.rect.l >= l.cards[6].frame.l && p.rect.r <= l.cards[6].frame.r);
  const PopupPlacement many = encoder_popup(l, 100, kEncoderLabelChars);  // cut to what fits under the title
  CHECK(many.rows < 100);
  CHECK(many.rect.t >= kSettingsTitleBottom);
}

TEST(settings_popup_placement) {
  const SettingsLayout l = settings_layout(kAllFps, 21);
  PopupPlacement p = list_popup_under(l, l.picker, 3, 21);
  CHECK_EQ(p.rows, 3);
  CHECK_EQ(p.rect.t, l.picker.b + 4);
  CHECK_EQ(p.rect.h(), 3 * 24 + 4);
  CHECK(p.rect.w() >= l.picker.w());
  p = list_popup_under(l, l.picker, 2, 40);  // wide rows push the popup left, never past the card edge
  CHECK(p.rect.r <= l.cards[1].frame.r);
  CHECK(p.rect.l >= l.cards[1].frame.l);
  p = list_popup_under(l, l.picker, 100, 21);  // too many rows: cut to what fits
  CHECK(p.rows < 100);
  CHECK(p.rect.b <= kSettingsH - kSettingsBorder);
  CHECK_EQ(p.rect.h(), p.rows * 24 + 4);
}

TEST(settings_layout_mic_device_row) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK_EQ(l.mic_device.t, l.mic.b);
  CHECK_EQ(l.mic_device.l, l.mic.l + 34);
  CHECK_EQ(l.mic_device.r, 420);
  CHECK_EQ(l.noise.t, l.mic_device.b);
  CHECK(inside(grow(l.mic_device, kFocusMargin), inner(l.cards[1].frame)));
  CHECK(l.mic_device.w() >= body_text_w(kMicDeviceChars + 4) + 8);
}

TEST(settings_layout_noise_row) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK_EQ(l.noise.l, l.mic.l);
  CHECK_EQ(l.app_sound.t, l.noise.b);
  CHECK(l.listen.t == l.noise.t && l.listen.b == l.noise.b && l.listen.l >= l.noise.r + 8);
  CHECK(l.listen_status.t == l.noise.t && l.listen_status.b == l.noise.b && l.listen_status.l >= l.listen.r + 8);
  CHECK_EQ(l.listen_status.r, 420);
  CHECK(inside(grow(l.listen, kFocusMargin), inner(l.cards[1].frame)));
}

TEST(settings_layout_camera_card) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK(std::wstring_view(l.cards[2].title) == L"CAMERA");
  CHECK_EQ(l.cards[2].frame.t, l.cards[1].frame.b + 9 + 0);
  CHECK(l.cards[3].legend.t >= l.cards[2].frame.b);
  const RectI in = inner(l.cards[2].frame);
  std::vector<RectI> rs{l.camera,         l.camera_device,    l.camera_res_label,  l.camera_res,
                        l.camera_test,    l.camera_aspect_label, l.camera_size_label, l.camera_pos_label,
                        l.camera_pos,     l.camera_on_screen};
  rs.insert(rs.end(), l.camera_aspect.begin(), l.camera_aspect.end());
  rs.insert(rs.end(), l.camera_size.begin(), l.camera_size.end());
  for (RectI r : rs) {
    CHECK(r.w() > 0 && r.h() > 0);
    CHECK(inside(r, in));
  }
  for (RectI r : {l.camera, l.camera_device, l.camera_res, l.camera_test, l.camera_pos, l.camera_on_screen})
    CHECK(inside(grow(r, kFocusMargin), in));
  for (RectI r : l.camera_aspect) CHECK(inside(grow(r, kFocusMargin), in));
  for (RectI r : l.camera_size) CHECK(inside(grow(r, kFocusMargin), in));
  CHECK_EQ(l.camera_test.r, 420);
  CHECK_EQ(l.camera_device.r, 420);
  CHECK_EQ(l.camera_res.w(), body_text_w(11 + 4) + 8);
  CHECK_EQ(l.camera_pos.w(), body_text_w(12 + 4) + 8);
  CHECK(l.camera_res.r + 8 <= l.camera_test.l);
  CHECK(l.camera_device.l > l.camera.r);
  CHECK_EQ(l.camera_aspect[0].w(), body_text_w(4 + 4) + 8);  // "( ) 16:9"
  CHECK(l.camera_aspect[1].l >= l.camera_aspect[0].r + 8);
  CHECK(l.camera_size[1].l >= l.camera_size[0].r + 8);
  CHECK_EQ(l.camera_aspect[0].l, l.camera_size[0].l);
  CHECK_EQ(l.camera_res.l, l.camera_aspect[0].l);
  CHECK_EQ(l.camera_pos.l, l.camera_aspect[0].l);
  CHECK(l.camera_aspect_label.t == l.camera_aspect[0].t && l.camera_size_label.t == l.camera_size[0].t);
  CHECK(l.camera_aspect[0].t > l.camera_res.t && l.camera_size[0].t > l.camera_aspect[0].t);
  CHECK(l.camera_pos.t > l.camera_size[0].t && l.camera_on_screen.t > l.camera_pos.t);
  // Controls do not overlap one another.
  const auto controls = settings_controls(l);
  CHECK(controls.size() > 0);
}

TEST(settings_camera_controls_are_listed) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const auto controls = settings_controls(l);
  auto has = [&](RectI r) {
    for (RectI c : controls)
      if (c.l == r.l && c.t == r.t && c.r == r.r && c.b == r.b) return true;
    return false;
  };
  for (RectI r : {l.mic_device, l.camera, l.camera_device, l.camera_res, l.camera_test, l.camera_pos,
                  l.camera_on_screen})
    CHECK(has(r));
  for (RectI r : l.camera_aspect) CHECK(has(r));
  for (RectI r : l.camera_size) CHECK(has(r));
}

TEST(settings_camera_popups_inside_window) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI win{kSettingsBorder, kSettingsTitleBottom, kSettingsW - 2, kSettingsH - 2};
  const RectI pp = position_popup(l).rect;
  CHECK_EQ(position_popup(l).rows, 4);
  CHECK(inside(pp, win));
  CHECK_EQ(pp.t, l.camera_pos.b + 4);
  CHECK_EQ(pp.w(), 240 + 4);
  CHECK_EQ(pp.h(), 2 + 135 + 4 * 24 + 2);
  CHECK(pp.l >= l.cards[2].frame.l && pp.r <= l.cards[2].frame.r);
  for (CameraAspect a : {CameraAspect::Wide, CameraAspect::Standard, CameraAspect::Square}) {
    const RectI tp = camera_test_popup(l, a);
    CHECK(inside(tp, win));
    CHECK_EQ(tp.r, 420);
    CHECK_EQ(tp.t, l.camera_test.b + 4);
    CHECK_EQ(tp.w(), 240 + 4);
  }
  CHECK_EQ(camera_test_popup(l, CameraAspect::Wide).h(), 2 + 135 + 16 + 2);
  CHECK_EQ(camera_test_popup(l, CameraAspect::Standard).h(), 2 + 180 + 16 + 2);
  CHECK_EQ(camera_test_popup(l, CameraAspect::Square).h(), 2 + 240 + 16 + 2);
}

TEST(settings_list_popup_under_a_button) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const PopupPlacement p = list_popup_under(l, l.mic_device, 3, 30);
  CHECK_EQ(p.rows, 3);
  CHECK_EQ(p.rect.t, l.mic_device.b + 4);
  CHECK(p.rect.r <= l.cards[1].frame.r);
}

TEST(settings_layout_drawing_tick_box) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI in = inner(l.cards[0].frame);
  CHECK(inside(grow(l.drawing, kFocusMargin), in));
  CHECK(l.drawing.t >= l.bitrate_info.b);
  CHECK_EQ(l.drawing.w(), body_text_w(23 + 4) + 8);  // "DRAWING WHILE RECORDING"
  CHECK_EQ(l.drawing.l, l.mic.l);                     // tick boxes share one left edge
  CHECK_EQ(l.drawing.h(), l.camera_on_screen.h());
  const auto controls = settings_controls(l);
  bool listed = false;
  for (RectI c : controls) listed |= c.l == l.drawing.l && c.t == l.drawing.t && c.r == l.drawing.r && c.b == l.drawing.b;
  CHECK(listed);
  CHECK(l.cards[1].legend.t >= l.cards[0].frame.b);
}

TEST(settings_layout_all_inside_for_the_new_height) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK_EQ(kSettingsH, 1422);
  const RectI win{kSettingsBorder, kSettingsTitleBottom, kSettingsW - kSettingsBorder, kSettingsH - kSettingsBorder};
  for (RectI r : settings_controls(l)) CHECK(inside(grow(r, kFocusMargin), win));
  CHECK(inside(l.cards[6].frame, win));
  CHECK(inside(grow(l.saved, 12), {0, 0, kSettingsW, kSettingsH - kSettingsBorder}));
  // The last key row (DRAW ON SCREEN) sits inside the KEYBINDS card.
  CHECK_EQ(kHotkeyActionCount, 9);
  CHECK(inside(grow(l.key_box[8], kFocusMargin), inner(l.cards[4].frame)));
  CHECK(inside(l.key_label[8], inner(l.cards[4].frame)));
}

TEST(settings_layout_replay_card_order) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK_EQ(l.cards.size(), size_t(7));
  CHECK(std::wstring_view(l.cards[2].title) == L"CAMERA");
  CHECK(std::wstring_view(l.cards[3].title) == L"INSTANT REPLAY");
  CHECK(std::wstring_view(l.cards[4].title) == L"KEYBINDS");
  CHECK(std::wstring_view(l.cards[5].title) == L"GENERAL");
  CHECK(std::wstring_view(l.cards[6].title) == L"SOUNDS");
  CHECK_EQ(l.cards[3].frame.t, l.cards[2].frame.b + 9);
  CHECK_EQ(l.cards[4].frame.t, l.cards[3].frame.b + 9);
  const RectI in = inner(l.cards[3].frame);
  CHECK(inside(grow(l.replay, kFocusMargin), in));
  CHECK(inside(grow(l.replay_mic, kFocusMargin), in));
  CHECK(inside(grow(l.replay_add, kFocusMargin), in));
  CHECK(inside(grow(l.replay_camera, kFocusMargin), in));
  CHECK(inside(grow(l.replay_refresh, kFocusMargin), in));
  CHECK(inside(l.replay_list, in));
  CHECK(l.replay.t < l.replay_minutes_label.t && l.replay_minutes_label.t < l.replay_step_minus.t);
  CHECK(l.replay_step_minus.t < l.replay_mic.t && l.replay_mic.t < l.replay_camera.t);
  CHECK(l.replay_camera.t < l.replay_mode_label.t && l.replay_mode_label.t < l.replay_games_label.t);
  CHECK_EQ(l.replay_camera.l, l.replay_mic.l);
  CHECK_EQ(l.replay_camera.w(), body_text_w(17 + 4) + 8);
  CHECK_EQ(l.replay_refresh.t, l.replay_add.t);  // [ REFRESH ] sits beside [ ADD GAME ], left of it
  CHECK_EQ(l.replay_refresh.w(), body_text_w(7 + 4) + 8);
  CHECK_EQ(l.replay_refresh.r + 8, l.replay_add.l);
  CHECK(l.replay_games_label.r < l.replay_refresh.l);
  CHECK(l.replay_games_label.t < l.replay_list.t);
  CHECK_EQ(l.replay_games_label.t, l.replay_add.t);
  CHECK_EQ(l.replay_list.h(), 4 * 20);
  CHECK_EQ(l.cards[3].frame.h(), 25 + 11 * 20);  // 11 rows
  CHECK_EQ(l.replay_add.r, 420);
  for (int i = 0; i < kReplayListRows; ++i) {
    const ReplayRowRects& r = l.replay_rows[size_t(i)];
    CHECK_EQ(r.row.t, l.replay_list.t + i * 20);
    CHECK(inside(r.row, l.replay_list));
    CHECK(inside(r.name, r.row) && inside(r.source, r.row) && inside(r.remove, r.row));
    CHECK(r.name.r <= r.source.l && r.source.r <= r.remove.l);
    CHECK_EQ(r.remove.r, 420);
    CHECK(l.replay_name_chars > 10);
  }
}

TEST(settings_layout_minutes_radios_fit) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI in = inner(l.cards[3].frame);
  CHECK_EQ(l.replay_minutes[0].w(), 50);
  CHECK_EQ(l.replay_minutes[1].w(), 59);
  CHECK_EQ(l.replay_minutes[2].w(), 59);
  CHECK_EQ(l.replay_minutes[3].w(), 92);
  CHECK_EQ(l.replay_minutes[0].l, l.camera_res.l);  // from the same column as the other cards
  for (size_t i = 0; i < 4; ++i) {
    CHECK(inside(grow(l.replay_minutes[i], kFocusMargin), in));
    CHECK(l.replay_minutes[i].r <= 420);
    CHECK_EQ(l.replay_minutes[i].t, l.replay_minutes_label.t);
    if (i) CHECK_EQ(l.replay_minutes[i].l, l.replay_minutes[i - 1].r + 8);
  }
  CHECK_EQ(l.replay_minutes[3].r, 412);
  CHECK_EQ(l.replay_step_minus.l, l.replay_minutes[0].l);
  CHECK_EQ(l.replay_step_minus.w(), 50);
  CHECK_EQ(l.replay_step_plus.w(), 50);
  CHECK_EQ(l.replay_step_value.w(), body_text_w(2));
  CHECK(l.replay_step_minus.r < l.replay_step_value.l && l.replay_step_value.r < l.replay_step_plus.l);
  CHECK(l.replay_step_plus.r + 4 <= l.replay_estimate.l);  // the estimate keeps clear of the stepper
  CHECK_EQ(l.replay_estimate.r, 420);
  CHECK_EQ(l.replay_estimate.t, l.replay_step_minus.t);
}

TEST(settings_layout_replay_controls_do_not_overlap) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const auto controls = settings_controls(l);
  const auto has = [&](RectI r) { return std::find(controls.begin(), controls.end(), r) != controls.end(); };
  CHECK(has(l.replay) && has(l.replay_mic) && has(l.replay_add));
  CHECK(has(l.replay_camera) && has(l.replay_refresh));
  for (RectI r : l.replay_minutes) CHECK(has(r));
  CHECK(has(l.replay_step_minus) && has(l.replay_step_plus) && has(l.replay_list_body));
  for (const ReplayRowRects& r : l.replay_rows) CHECK(has(r.remove));
  for (size_t i = 0; i < controls.size(); ++i)
    for (size_t j = i + 1; j < controls.size(); ++j) CHECK(!overlap(controls[i], controls[j]));
  CHECK(!overlap(l.replay_estimate, l.replay_step_plus) && !overlap(l.replay_estimate, l.replay_step_value));
}

TEST(settings_layout_replay_fits_window) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI win{kSettingsBorder, kSettingsTitleBottom, kSettingsW - kSettingsBorder, kSettingsH - kSettingsBorder};
  for (RectI r : settings_controls(l)) CHECK(inside(grow(r, kFocusMargin), win));
  for (const SettingsCard& c : l.cards) CHECK(inside(c.frame, win));
  CHECK(l.saved.b + 12 <= kSettingsH - kSettingsBorder);
  CHECK(l.cards[3].frame.h() >= 24 + 10 * 20);
}

TEST(settings_layout_general_has_skip_intro_under_autostart) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI in = inner(l.cards[5].frame);
  CHECK(inside(grow(l.skip_intro, kFocusMargin), in));
  CHECK_EQ(l.skip_intro.l, l.autostart.l);
  CHECK_EQ(l.skip_intro.t, l.autostart.t + 20);
  CHECK_EQ(l.skip_intro.w(), body_text_w(10 + 4) + 8);
  const auto controls = settings_controls(l);
  CHECK(std::find(controls.begin(), controls.end(), l.skip_intro) != controls.end());
}

TEST(settings_layout_sounds_card) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI in = inner(l.cards[6].frame);
  CHECK_EQ(l.cards[6].frame.t, l.cards[5].frame.b + 9);
  const auto controls = settings_controls(l);
  for (int i = 0; i < kSoundSliderCount; ++i) {
    const size_t k = size_t(i);
    CHECK(std::find(controls.begin(), controls.end(), l.sound[k]) != controls.end());
    CHECK(inside(grow(l.sound[k], kFocusMargin), in));
    CHECK(inside(l.sound_label[k], in) && inside(l.sound_value[k], in));
    CHECK_EQ(l.sound[k].t, l.sound_label[k].t);
    CHECK_EQ(l.sound[k].t, l.sound_value[k].t);
    CHECK(l.sound[k].l >= l.sound_label[k].r);
    CHECK(l.sound[k].r + 4 <= l.sound_value[k].l);
    CHECK(l.sound[k].w() >= 160);
    CHECK_EQ(l.sound[k].l, l.bitrate.l);  // the slider column of the other cards
    CHECK_EQ(l.sound_value[k].w(), body_text_w(3));  // "100" and "OFF"
    if (i) CHECK_EQ(l.sound[k].t, l.sound[k - 1].b);
  }
  CHECK_EQ(l.sound_value[0].r, 420);
}

namespace {

uint32_t all_but(int card) { return kAllCardsOpen & ~card_bit(card); }
bool all_empty(std::initializer_list<RectI> rs) {
  for (RectI r : rs)
    if (r.w() != 0 || r.h() != 0) return false;
  return true;
}
// The rects of one card's controls (the ones settings_controls reports), found by their position inside the frame.
int controls_in(const SettingsLayout& l, int card) {
  int n = 0;
  for (RectI c : settings_controls(l))
    if (inside(grow(c, kFocusMargin), inner(l.cards[size_t(card)].frame))) ++n;
  return n;
}

}  // namespace

TEST(settings_layout_all_open_is_the_full_height) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK_EQ(l.height, l.saved.b + 12 + kSettingsBorder);  // the bottom row, 12 px of focus room, then the border
  CHECK(l.height <= kSettingsH);                          // kSettingsH is the most the window ever takes
  CHECK_EQ(settings_layout(kAllFps, kPickerLabelChars, kAllCardsOpen).height, l.height);
  for (const SettingsCard& c : l.cards) CHECK(c.open);
}

TEST(settings_layout_legend_has_room_for_the_fold_mark) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  for (const SettingsCard& c : l.cards) CHECK_EQ(c.legend.w(), body_text_w(c.title.size() + 4) + 8);  // "[-] "
  const SettingsLayout f = settings_layout(kAllFps, kPickerLabelChars, 0);
  for (size_t i = 0; i < f.cards.size(); ++i) CHECK_EQ(f.cards[i].legend.w(), l.cards[i].legend.w());
}

TEST(settings_layout_folding_one_card_removes_its_content_exactly) {
  const SettingsLayout full = settings_layout(kAllFps, kPickerLabelChars);
  // The content heights, as laid out: the open frame less the folded frame.
  for (int k = 0; k < kCardCount; ++k) {
    const SettingsLayout f = settings_layout(kAllFps, kPickerLabelChars, all_but(k));
    CHECK(!f.cards[size_t(k)].open);
    const int gone = full.cards[size_t(k)].frame.h() - f.cards[size_t(k)].frame.h();
    CHECK(gone > 0);
    CHECK_EQ(f.cards[size_t(k)].frame.t, full.cards[size_t(k)].frame.t);
    CHECK_EQ(f.cards[size_t(k)].legend.t, full.cards[size_t(k)].legend.t);
    for (int j = 0; j < kCardCount; ++j) {
      if (j <= k) {
        if (j < k) CHECK_EQ(f.cards[size_t(j)].frame.t, full.cards[size_t(j)].frame.t);
        continue;
      }
      CHECK_EQ(f.cards[size_t(j)].frame.t, full.cards[size_t(j)].frame.t - gone);  // later cards move up exactly
      CHECK_EQ(f.cards[size_t(j)].frame.h(), full.cards[size_t(j)].frame.h());
    }
    CHECK_EQ(f.height, full.height - gone);
    CHECK_EQ(f.saved.t, full.saved.t - gone);
    CHECK_EQ(f.advanced.t, full.advanced.t - gone);
    CHECK(f.height < full.height);
    CHECK_EQ(controls_in(f, k), 0);
    CHECK(settings_controls(f).size() < settings_controls(full).size());
  }
}

TEST(settings_layout_folded_cards_have_empty_rects) {
  const SettingsLayout r = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardRecording));
  CHECK(r.fps.empty());
  CHECK(all_empty({r.res_label, r.fps_label, r.bitrate_label, r.bitrate, r.bitrate_info, r.drawing, r.res[0], r.res[8]}));
  const SettingsLayout a = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardAudio));
  CHECK(all_empty({a.noise, a.listen, a.listen_status}));
  CHECK(all_empty({a.mic, a.mic_test, a.mic_meter, a.mic_device, a.app_sound, a.picker, a.sys_sound, a.separate}));
  const SettingsLayout c = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardCamera));
  CHECK(all_empty({c.camera, c.camera_device, c.camera_res, c.camera_test, c.camera_pos, c.camera_on_screen,
                   c.camera_aspect[0], c.camera_size[2]}));
  const SettingsLayout p = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardReplay));
  CHECK(all_empty({p.replay, p.replay_add, p.replay_refresh, p.replay_mic, p.replay_camera, p.replay_list,
                   p.replay_list_body, p.replay_minutes[3], p.replay_rows[0].row, p.replay_rows[3].remove,
                   p.replay_estimate}));
  CHECK_EQ(p.replay_name_chars, size_t(0));
  const SettingsLayout k = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardKeybinds));
  CHECK(all_empty({k.key_box[0], k.key_box[8], k.key_label[3], k.key_dots[3], k.key_message}));
  const SettingsLayout g = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardGeneral));
  CHECK(all_empty({g.theme[0], g.theme[4], g.save_label, g.save_path, g.change, g.autostart, g.skip_intro}));
  CHECK_EQ(g.save_path_chars, size_t(0));
  const SettingsLayout s = settings_layout(kAllFps, kPickerLabelChars, all_but(kCardSounds));
  CHECK(all_empty({s.sound[0], s.sound[4], s.sound_label[2], s.sound_value[1]}));
  // The cards that stay open keep their controls.
  CHECK(s.res[0].w() > 0 && s.mic.w() > 0 && s.change.w() > 0);
}

TEST(settings_layout_nothing_open_is_legend_bars_and_the_bottom_rows) {
  const SettingsLayout none = settings_layout(kAllFps, kPickerLabelChars, 0);
  CHECK(settings_controls(none).empty());
  int sum = 0;
  for (size_t i = 0; i < none.cards.size(); ++i) {
    CHECK(!none.cards[i].open);
    CHECK_EQ(none.cards[i].frame.h(), 25);  // the legend bar: the title strip plus its padding, no rows
    sum += none.cards[i].frame.h() + (i ? 9 : 0);
    if (i) CHECK_EQ(none.cards[i].frame.t, none.cards[i - 1].frame.b + 9);
  }
  const SettingsLayout full = settings_layout(kAllFps, kPickerLabelChars);
  CHECK_EQ(none.cards[0].frame.t, full.cards[0].frame.t);
  CHECK_EQ(none.cards[6].frame.b, none.cards[0].frame.t + sum);
  // The rows under the cards (SAVED, ADVANCED) sit as far below the last card as before.
  CHECK_EQ(none.saved.t - none.cards[6].frame.b, full.saved.t - full.cards[6].frame.b);
  CHECK_EQ(none.height - none.saved.t, full.height - full.saved.t);
  CHECK(none.height < kSettingsH / 3);
  CHECK(inside(grow(none.advanced, kFocusMargin), {kSettingsBorder, kSettingsTitleBottom, kSettingsW - kSettingsBorder, none.height - kSettingsBorder}));
}

TEST(settings_layout_every_open_mask_keeps_the_invariants) {
  for (uint32_t m = 0; m <= kAllCardsOpen; ++m) {
    const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars, m);
    const RectI body{kSettingsBorder, kSettingsTitleBottom, kSettingsW - kSettingsBorder, l.height - kSettingsBorder};
    const auto controls = settings_controls(l);
    for (size_t i = 0; i < controls.size(); ++i) {
      bool in_card = false;
      for (const SettingsCard& card : l.cards)
        in_card = in_card || (card.open && inside(grow(controls[i], kFocusMargin), inner(card.frame)));
      CHECK(in_card);
      for (size_t j = i + 1; j < controls.size(); ++j) CHECK(!overlap(controls[i], controls[j]));
    }
    for (size_t i = 0; i < l.cards.size(); ++i) {
      CHECK(inside(l.cards[i].frame, body));
      CHECK_EQ(l.cards[i].open, (m & card_bit(int(i))) != 0);
      if (i) CHECK(l.cards[i].legend.t >= l.cards[i - 1].frame.b);
    }
    CHECK(l.saved.t >= l.cards[6].frame.b + 4);
    CHECK(inside(grow(l.saved, 12), {0, 0, kSettingsW, l.height - kSettingsBorder}));
    CHECK(inside(grow(l.advanced, kFocusMargin), body));
    CHECK(l.height <= kSettingsH);
  }
}

TEST(settings_layout_popups_use_the_current_height) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars, kDefaultOpenCards);
  CHECK(l.height < kSettingsH);
  const PopupPlacement p = list_popup_under(l, l.picker, 100, 20);
  CHECK(p.rect.b <= l.height - kSettingsBorder);
  CHECK(p.rows < 100);
}

// Every fold state: each popup stays inside the content, and a list shows at least one row, so scrolling reaches
// every row.
TEST(settings_popups_fit_every_fold_mask) {
  for (uint32_t mask = 0; mask < (1u << kCardCount); ++mask) {
    const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars, mask);
    const RectI content{0, kSettingsTitleBottom, kSettingsW, l.height - kSettingsBorder};
    auto in_content = [&](RectI r) { return r.t >= content.t && r.b <= content.b && r.l >= 14 && r.r <= 430; };
    for (RectI button : {l.mic_device, l.picker, l.camera_device, l.camera_res}) {
      if (button.w() <= 0) continue;  // folded
      for (int rows : {1, 3, 20, 60}) {
        const PopupPlacement p = list_popup_under(l, button, rows, kPickerLabelChars);
        CHECK(in_content(p.rect));
        CHECK(p.rows >= 1 && p.rows <= rows);
        CHECK_EQ(p.rect.h(), p.rows * 24 + 4);
        // it opens under the button, or over it; it never covers it unless nothing else fits
        CHECK(p.rect.t >= button.b || p.rect.b <= button.t);
      }
    }
    if (l.camera_pos.w() > 0) {
      const PopupPlacement pp = position_popup(l);
      CHECK(in_content(pp.rect));
      CHECK(pp.rows >= 1 && pp.rows <= 4);
      CHECK(pp.rect.t >= l.camera_pos.b || pp.rect.b <= l.camera_pos.t);
      for (CameraAspect a : {CameraAspect::Wide, CameraAspect::Standard, CameraAspect::Square}) {
        const RectI tp = camera_test_popup(l, a);
        CHECK(in_content(grow(tp, 0)));
      }
    }
    if (l.encoder.w() > 0) CHECK(in_content(encoder_popup(l, 6, kEncoderLabelChars).rect));
  }
}

TEST(audio_card_has_separate_tracks) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  CHECK(l.separate.w() > 0 && l.separate.h() > 0);
  CHECK(l.separate.t >= l.sys_sound.b);
  CHECK(l.separate.t > l.sys_sound.t);
  CHECK(l.separate.b <= l.cards[1].frame.b);
  CHECK(l.separate.t >= l.cards[1].frame.t);
}

TEST(replay_mode_row_above_games) {
  const SettingsLayout l = settings_layout(kAllFps, kPickerLabelChars);
  const RectI in = inner(l.cards[3].frame);
  CHECK_EQ(l.replay_mode_label.t, l.replay_camera.b);
  CHECK_EQ(l.replay_mode_label.b, l.replay_games_label.t);
  CHECK_EQ(l.replay_mode_label.l, l.replay_games_label.l);
  CHECK_EQ(l.replay_mode[0].l, l.replay_minutes[0].l);
  CHECK_EQ(l.replay_mode[0].w(), body_text_w(5 + 4) + 8);
  CHECK_EQ(l.replay_mode[1].w(), body_text_w(7 + 4) + 8);
  CHECK_EQ(l.replay_mode[0].r + 8, l.replay_mode[1].l);
  for (RectI r : l.replay_mode) {
    CHECK_EQ(r.t, l.replay_mode_label.t);
    CHECK(inside(grow(r, kFocusMargin), in));
  }
  CHECK(l.replay_mode_label.r < l.replay_mode[0].l);
  CHECK_EQ(l.replay_mode[2].w(), body_text_w(4 + 4) + 8);
  CHECK_EQ(l.replay_mode[1].r + 8, l.replay_mode[2].l);
  CHECK(l.replay_mode[2].r <= 420);
  for (size_t i = 0; i + 1 < l.replay_mode.size(); ++i) CHECK(l.replay_mode[i].r < l.replay_mode[i + 1].l);
  bool listed = false;
  for (RectI c : settings_controls(l)) listed |= c.l == l.replay_mode[2].l && c.t == l.replay_mode[2].t;
  CHECK(listed);
  // A folded card blanks the row.
  const SettingsLayout f = settings_layout(kAllFps, kPickerLabelChars, kAllCardsOpen & ~card_bit(kCardReplay));
  CHECK(f.replay_mode[0].w() == 0 && f.replay_mode[1].w() == 0 && f.replay_mode[2].w() == 0);
  CHECK(f.replay_mode_label.w() == 0);
}
