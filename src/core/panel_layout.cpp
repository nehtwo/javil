#include "core/panel_layout.h"

#include <algorithm>

#include "core/pixelart.h"

namespace javil::panel {
namespace {

constexpr int kLine = 14, kButtonH = 16, kSliderH = 13;
constexpr RectI kInner{11, 11, 793, 665};  // inside the inner frame line

RectI line(int l, int t, int r) { return {l, t, r, t + kLine}; }
RectI button(int l, int t, int r) { return {l, t, r, t + kButtonH}; }
// A tick box and its text: a 10 px box, a 6 px gap.
RectI tick(int l, int t, size_t chars) { return {l, t, l + 16 + text_w(chars), t + 15}; }
RectI head(int l, int t, size_t chars) { return {l, t, l + text_w(chars) + 10, t + kLine}; }

StepperRects stepper(int l, int t, int r) {
  const RectI all = button(l, t, r);
  constexpr int kArrow = 15;
  return {all, {l, all.t, l + kArrow, all.b}, {l + kArrow, all.t, r - kArrow, all.b}, {r - kArrow, all.t, r, all.b}};
}

// [l, r) cut into even parts that touch.
template <class Out>
void split(Out& out, int l, int t, int r) {
  const int n = int(out.size());
  for (int i = 0; i < n; ++i) out[size_t(i)] = button(l + (r - l) * i / n, t, l + (r - l) * (i + 1) / n);
}

void capture_page(Layout& l, const std::vector<int>& fps_values) {
  l.recording_head = head(22, 469, 9);
  l.res_label = line(22, 489, 92);
  l.res = stepper(100, 488, 198);
  l.fps_label = line(22, 507, 92);
  l.fps.resize(fps_values.size());
  split(l.fps, 22, 521, 198);
  l.bitrate_label = line(22, 540, 198);
  l.bitrate = {22, 557, 198, 557 + kSliderH};
  l.bitrate_band = line(22, 570, 198);
  l.drawing = tick(22, 585, 18);
  l.encoder_label = line(22, 605, 71);
  split(l.encoder, 100, 604, 198);

  l.audio_head = head(218, 469, 5);
  l.mic = tick(218, 488, 10);
  l.mic_test = button(340, 488, 394);
  l.mic_device = stepper(218, 506, 394);
  l.noise = tick(218, 525, 12);
  l.listen = button(340, 525, 394);
  l.app_sound = tick(218, 542, 17);
  l.picker = button(218, 558, 394);
  l.sys_sound = tick(218, 577, 17);
  l.separate = tick(218, 593, 15);

  l.camera_head = head(414, 469, 6);
  l.camera = tick(414, 488, 6);
  l.camera_test = button(536, 488, 590);
  l.camera_device = stepper(414, 505, 590);
  l.camera_res_label = line(414, 525, 442);
  l.camera_res = stepper(464, 524, 590);
  l.camera_aspect_label = line(414, 542, 456);
  split(l.camera_aspect, 414, 556, 590);
  l.camera_size_label = line(414, 574, 442);
  split(l.camera_size, 414, 588, 590);
  l.camera_pos = stepper(414, 609, 590);
  l.camera_on_screen = tick(414, 627, 17);

  l.general_head = head(610, 469, 7);
  l.save_label = line(610, 489, 659);
  l.change = button(726, 488, 782);
  l.save_path = line(610, 504, 782);
  l.autostart = tick(610, 519, 18);
  l.skip_intro = tick(610, 535, 10);
  l.sounds_head = head(610, 555, 6);
  for (int i = 0; i < kSoundSliderCount; ++i) {
    const int t = 573 + i * 16;
    l.sound_label[size_t(i)] = line(610, t, 694);
    l.sound[size_t(i)] = {700, t, 755, t + kSliderH};
    l.sound_value[size_t(i)] = line(761, t, 782);
  }
  for (int x : {208, 404, 600}) l.rules.push_back({x, 469, x + 1, 659});
}

void replay_page(Layout& l, const std::array<size_t, kHotkeyActionCount>& key_chars) {
  l.replay_head = head(22, 469, 14);
  l.replay = tick(22, 488, 14);
  l.replay_minutes_label = line(22, 505, 222);
  split(l.replay_minutes, 22, 521, 222);
  l.replay_slider = {22, 537, 222, 537 + kSliderH};
  l.replay_mode_label = line(22, 552, 50);
  split(l.replay_mode, 22, 566, 222);
  l.replay_mic = tick(22, 587, 14);
  l.replay_camera = tick(22, 603, 17);
  l.replay_estimate = line(22, 619, 222);

  l.games_head = head(242, 469, 5);
  l.replay_list = {242, 487, 474, 611};
  for (int i = 0; i < kReplayRows; ++i) {
    const int t = 488 + i * 21;
    GameRowRects& r = l.replay_rows[size_t(i)];
    r.row = {243, t, 473, t + 21};
    r.name = line(247, t + 3, 377);
    r.source = line(380, t + 3, 450);
    r.remove = {452, t + 2, 469, t + 18};
  }
  l.replay_note = line(247, 595, 469);
  l.replay_refresh = button(242, 617, 355);
  l.replay_add = button(361, 617, 474);

  l.keys_head = head(494, 469, 8);
  for (int i = 0; i < kHotkeyActionCount; ++i) {
    const int t = 487 + i * 16;
    const int w = std::max(89, text_w(std::min(key_chars[size_t(i)], kKeyChars)) + 12);
    l.key_box[size_t(i)] = {782 - w, t, 782, t + 15};
    l.key_label[size_t(i)] = line(494, t, 641);
  }
  l.key_message = {494, 634, 782, 634 + 2 * kLine};
  for (int x : {232, 484}) l.rules.push_back({x, 469, x + 1, 659});
}

// Where a popup next to a button goes: under it, else over it, else on the side with more room. `fixed` is its height
// without rows.
Popup place(RectI button, int left, int w, int fixed, int rows) {
  const int below = button.b + 3, above = button.t - 3;
  auto fits = [&](int room) { return room < fixed ? -1 : (room - fixed) / kPopupRow; };
  const int fit_below = fits(kInner.b - below), fit_above = fits(above - kInner.t);
  const bool under = fit_below >= rows || (fit_above < rows && fit_below >= fit_above);
  const int n = std::max(0, std::min(rows, under ? fit_below : fit_above));
  const int h = fixed + n * kPopupRow;
  const int t = under ? below : above - h;
  const int l = std::clamp(left, kInner.l, kInner.r - w);
  return {{l, t, l + w, t + h}, n};
}

}  // namespace

int text_w(size_t chars) { return int(chars) * 7; }

Layout layout(Page page, const std::vector<int>& fps_values, const std::array<size_t, kHotkeyActionCount>& key_chars) {
  Layout l{};
  l.header = {11, 11, 793, kHeaderBottom};
  l.wordmark = {22, 17, 100, 48};
  l.tagline = line(113, 17, 323);  // 30 characters, and a second line under it
  l.pages = {button(328, 22, 389), button(389, 22, 491)};
  l.theme_name = line(499, 20, 576);
  for (int i = 0; i < kThemeCount - 1; ++i) l.theme[size_t(i)] = {582 + 22 * i, 15, 582 + 22 * i + kArchW, 15 + kArchH};
  l.theme_shown = {730, 15, 730 + kArchW, 15 + kArchH};
  l.theme_arrow = {717, 20, 723, 34};
  l.theme_button = {714, l.theme_shown.t, l.theme_shown.r, l.theme_shown.b};
  l.close = {789 - kCross, 15, 789, 15 + kCross};
  for (const auto& [a, b] : {std::pair{22, 182}, {190, 464}, {472, 782}}) l.rules.push_back({a, 48, b, 49});
  for (const auto& [a, b] : {std::pair{22, 296}, {304, 594}, {602, 782}}) l.rules.push_back({a, 461, b, 462});

  l.screen = {22, 55, 782, 455};
  l.stage = {31, 84, 635, 446};
  l.saved = line(31, 61, 145);
  l.playing_head = line(41, 397, 623);
  l.playing = {41, 412, 623, 436};
  l.no_game = line(41, 422, 623);
  l.ro_fps = {644, 83, 773, 107};
  for (int i = 0; i < 3; ++i) l.ro_row[size_t(i)] = line(644, 107 + i * kLine, 773);
  for (int i = 0; i < 5; ++i) l.ro_state[size_t(i)] = line(644, 161 + i * kLine, 773);
  l.mic_level = line(644, 243, 773);
  l.meter = {644, 260, 773, 272};
  l.replay_kept = line(644, 277, 773);
  l.replay_bar = {644, 294, 773, 307};
  for (int i = 0; i < 5; ++i) l.ro_more[size_t(i)] = line(644, (i < 3 ? 312 : 319) + i * kLine, 773);
  l.mic_message = {644, 410, 773, 438};

  if (page == Page::Capture) capture_page(l, fps_values);
  else replay_page(l, key_chars);
  return l;
}

float fit_scale(float dpi_scale, int work_w) {
  return work_w > 0 ? std::min(dpi_scale, float(work_w) / float(kW)) : dpi_scale;
}

Popup list_popup_under(const Layout&, RectI button, int rows, size_t widest_chars) {
  const int w = std::min(std::max(button.w(), text_w(widest_chars) + 14), kInner.w());
  return place(button, button.l, w, 2, std::max(rows, 0));
}

Popup position_popup(const Layout& l) { return place(l.camera_pos.all, l.camera_pos.all.l, 242, 2 + 135, 4); }

RectI camera_test_popup(const Layout& l, CameraAspect a) {
  const int h = a == CameraAspect::Wide ? 135 : a == CameraAspect::Standard ? 180 : 240;
  return place(l.camera_test, l.camera_test.r - 242, 242, 2 + h + 16, 0).rect;
}

}  // namespace javil::panel
