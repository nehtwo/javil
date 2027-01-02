#include "core/panel_layout.h"

#include <algorithm>

#include "core/pixelart.h"

namespace javil::panel {
namespace {

constexpr int kButtonH = 16, kSliderH = 13;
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
  l.mic_line = line(218, 616, 394);
  l.mic_bar = {287, 616, 394, 616 + kSliderH};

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
  l.replay_list = {242, 487, 474, 551};
  for (int i = 0; i < kReplayRows; ++i) {
    const int t = 488 + i * 21;
    GameRowRects& r = l.replay_rows[size_t(i)];
    r.row = {243, t, 473, t + 21};
    r.name = line(247, t + 3, 377);
    r.source = line(380, t + 3, 450);
    r.remove = {452, t + 2, 469, t + 18};
  }
  l.replay_note = line(l.games_head.r + 10, 469, 474);
  l.replay_refresh = button(242, 556, 355);
  l.replay_add = button(361, 556, 474);

  l.sessions_head = head(242, 580, 8);
  l.sessions = tick(242, 596, 20);
  l.sessions_label = line(242, 612, 474);
  l.sessions_slider = {242, 626, 474, 626 + kSliderH};
  l.sessions_text = line(242, 640, 474);

  l.keys_head = head(494, 469, 8);
  for (int i = 0; i < kHotkeyActionCount; ++i) {
    const int t = 484 + i * 15;
    const int w = std::max(89, text_w(std::min(key_chars[size_t(i)], kKeyChars)) + 12);
    l.key_box[size_t(i)] = {782 - w, t, 782, t + 14};
    l.key_label[size_t(i)] = line(494, t, 641);
  }
  l.key_message = {494, 634, 782, 634 + 2 * kLine};
  for (int x : {232, 484}) l.rules.push_back({x, 469, x + 1, 659});
}

void recent_clips(Layout& l) {
  l.recent_head = line(644, 62, 774);
  for (int i = 0; i < kRecentClips; ++i) {
    const int t = 80 + 86 * i;
    l.recent[size_t(i)] = {{644, t - 2, 774, t + 84}, {648, t, 769, t + 69}, line(647, t + 70, 771), {}};
  }
  l.recent_all = {644, 78, 774, 424};
  l.all_clips = button(644, 428, 774);
}

void controls(Layout& l) {
  l.status = line(34, 64, 540);
  l.last_clip = {552, 62, 635, 80};
  l.playing_head = line(41, 397, 398);
  l.playing = {41, 412, 398, 436};
  l.no_game = line(41, 422, 398);
  l.save_replay = {404, 412, 512, 436};
  l.record = {519, 412, 625, 436};
}

void last_clip_view(Layout& l) {
  l.stage = {31, 84, 635, 394};
  l.clip_line = line(34, 64, 540);
  l.size_slider = {352, 65, 534, 65 + kSliderH};
  l.clip_delete = button(546, 63, 602);
  l.clip_close = button(609, 63, 635);
  l.video = {32, 85, 634, 393};
  l.clip_larger = larger_icon(l.video, {});
  l.play = button(34, 401, 80);
  l.clip_time = line(88, 403, 185);
  l.seek = {192, 403, 528, 403 + kSliderH};
  l.keeps = line(538, 403, 635);
  l.last_crop_label = line(34, 427, 62);
  l.last_crop = stepper(66, 426, 148);
  l.last_size_label = line(158, 427, 186);
  l.last_size = stepper(190, 426, 316);
  l.last_sound = button(326, 426, 424);
  l.save_undo = button(434, 426, 488);
  l.save_clip = {498, 424, 635, 444};
}

void grid_page(Layout& l) {
  l.screen = {22, 55, 782, 656};
  l.games_list_head = head(34, 66, 5);
  l.games_list = {32, 87, 179, 87 + 20 * kGroupRows};
  for (int i = 0; i < kGroupRows; ++i) l.group[size_t(i)] = {32, 87 + 20 * i, 179, 105 + 20 * i};
  l.games_rule = {188, 66, 189, 645};
  l.disk_lines = {34, 590, 179, 590 + 2 * kLine};
  l.open_folder = button(34, 626, 178);
  l.grid_title = line(200, 66, 500);
  l.grid_range = line(600, 66, 761);
  l.grid = {197, 84, 771, 645};
  for (int i = 0; i < kGridCells; ++i) {
    const int x = 200 + 144 * (i % kGridCols), y = 88 + 140 * (i / kGridCols);
    l.cell[size_t(i)] = {{x - 3, y - 3, x + 139, y + 115}, {x, y, x + 136, y + 78}, line(x + 1, y + 84, x + 135),
                         line(x + 1, y + 84 + kLine, x + 135)};
  }
}

void shots_page(Layout& l) {
  grid_page(l);
  l.games_list_head = head(34, 66, 4);
  for (size_t i = 3; i < l.group.size(); ++i) l.group[i] = {};
  l.keep_copied = tick(34, 552, 16);
}

void shot_page(Layout& l) {
  l.screen = {22, 55, 782, 656};
  l.shot_line = line(33, 64, 520);
  l.shot_copy = button(538, 63, 582);
  l.shot_folder = button(588, 63, 643);
  l.shot_delete = button(649, 63, 704);
  l.shot_close = button(710, 63, 771);
  l.shot = {32, 86, 772, 646};
}

void player_page(Layout& l) {
  l.clip_line = line(33, 64, 402);
  l.clip_copy = button(410, 63, 454);
  l.clip_folder = button(460, 63, 515);
  l.clip_delete = button(521, 63, 576);
  l.clip_close = button(582, 63, 632);
  l.video = {32, 85, 634, 423};
  l.clip_larger = larger_icon(l.video, {});
  l.play = button(36, 427, 82);
  l.clip_time = line(88, 428, 185);
  l.seek = {192, 428, 528, 428 + kSliderH};
  l.keeps = line(536, 428, 628);
  l.tracks_head = head(22, 469, 12);
  for (int i = 0; i < kTrackRows; ++i) l.track[size_t(i)] = {22, 489 + 18 * i, 198, 504 + 18 * i};
  for (int x : {208, 404, 600}) l.rules.push_back({x, 469, x + 1, 659});

  l.crop_head = head(218, 469, 4);
  l.crop = {button(218, 488, 277), button(277, 488, 335), button(335, 488, 394),
            button(218, 508, 277), button(277, 508, 335), button(335, 508, 394)};
  l.crop_size = line(218, 532, 394);
  l.crop_text = {line(218, 553, 394), line(218, 567, 394)};

  l.size_head = head(414, 469, 8);
  l.save_as = {button(414, 488, 502), button(502, 488, 590), button(414, 508, 590)};
  l.size_bytes = line(414, 532, 590);
  l.size_slider = {414, 549, 590, 549 + kSliderH};
  l.size_picture = line(414, 567, 590);
  l.size_text = {line(414, 585, 590), line(414, 599, 590)};

  l.save_head = head(610, 469, 4);
  l.save_length = line(610, 489, 782);
  l.save_tracks = line(610, 504, 782);
  l.save_size = line(610, 519, 782);
  l.save_clip = {610, 540, 782, 564};
  l.save_undo = button(610, 571, 782);
  l.save_text = {line(610, 594, 782), line(610, 608, 782)};
}

// The header's right end and the clip, as large as `room` allows, over its bar and one row of buttons.
void large_page(Layout& l, Size room) {
  const int by = room.w - kW, r = room.w, b = room.h;
  l.size = room;
  for (RectI* x : {&l.theme_shown, &l.theme_arrow, &l.theme_button, &l.close, &l.pages[0], &l.pages[1], &l.pages[2], &l.pages[3]}) x->l += by, x->r += by;
  for (RectI& x : l.theme) x.l += by, x.r += by;
  l.header.r += by;
  l.rules.back().r += by;
  l.screen = {22, 55, r - 22, b - 20};
  l.clip_line = line(33, 64, r - 293);
  l.clip_copy = button(r - 285, 63, r - 235);
  l.clip_folder = button(r - 229, 63, r - 168);
  l.clip_delete = button(r - 162, 63, r - 101);
  l.clip_close = button(r - 95, 63, r - 34);
  l.stage = {31, 84, r - 31, b - 80};
  l.video = {32, 85, r - 32, b - 81};
  l.clip_larger = larger_icon(l.video, {});
  l.seek = {34, b - 75, r - 34, b - 53};
  l.play = button(34, b - 45, 88);
  l.clip_time = line(98, b - 44, 217);
  l.keeps = line(227, b - 44, 332);
  l.save_undo = button(r - 241, b - 45, r - 183);
  l.save_clip = {r - 175, b - 47, r - 34, b - 27};
}

// Where a popup next to a button goes: under it, else over it, else on the side with more room. `fixed` is its height
// without rows.
Popup place(RectI button, int left, int w, int fixed, int rows, bool over = false) {
  const int below = button.b + 3, above = button.t - 3;
  auto fits = [&](int room) { return room < fixed ? -1 : (room - fixed) / kPopupRow; };
  const int fit_below = fits(kInner.b - below), fit_above = fits(above - kInner.t);
  const bool under = !over && (fit_below >= rows || (fit_above < rows && fit_below >= fit_above));
  const int n = std::max(0, std::min(rows, under ? fit_below : fit_above));
  const int h = fixed + n * kPopupRow;
  const int t = under ? below : above - h;
  const int l = std::clamp(left, kInner.l, kInner.r - w);
  return {{l, t, l + w, t + h}, n};
}

}  // namespace

int text_w(size_t chars) { return int(chars) * 7; }

RectI cell_delete(const ClipRects& c) { return button(c.picture.r - 58, c.picture.t + 3, c.picture.r - 3); }

RectI larger_icon(RectI video, Size clip) {
  constexpr int kSide = 23, kOff = 8;  // the corner itself is the crop box's
  if (clip.w > 0 && clip.h > 0) {
    const double by = std::min(double(video.w()) / clip.w, double(video.h()) / clip.h);
    // As fitted() does: a few pixels short of an edge reach it.
    auto spare = [](int room, double want) { return want * 20 >= room * 19 ? 0 : int(std::lround((room - want) / 2)); };
    const int x = spare(video.w(), clip.w * by), y = spare(video.h(), clip.h * by);
    if (video.w() - 2 * x >= kSide + 2 * kOff && video.h() - 2 * y >= kSide + 2 * kOff) video.r -= x, video.b -= y;
  }
  return {video.r - kOff - kSide, video.b - kOff - kSide, video.r - kOff, video.b - kOff};
}

RectI trim_handle(const Layout& l, float share, bool end) {
  if (share < 0 || share > 1) return {};
  const int x = l.seek.l + int(float(l.seek.w()) * share);
  return {end ? x : x - 6, l.seek.t - 2, end ? x + 6 : x, l.seek.b + 2};
}

RectI moment_cross(const Layout& l, float share) {
  if (share < 0 || share > 1) return {};
  const int x = l.seek.l + int(float(l.seek.w()) * share);
  return {x - 6, l.seek.t, x + 6, l.seek.b};
}

int moment_under(const Layout& l, const std::vector<int64_t>& moments, BarRange shown, int x) {
  int found = -1, nearest = 7;
  for (size_t i = 0; i < moments.size() && shown.to > shown.from; ++i) {
    const RectI r = moment_cross(l, bar_share(shown, moments[i]));
    if (r.w() == 0) continue;
    const int off = std::abs(x - (r.l + r.r) / 2);
    if (off < nearest) found = int(i), nearest = off;
  }
  return found;
}

RectI bar_strip(const Layout& l) { return {l.seek.l, l.seek.b + 3, l.seek.r, l.seek.b + 5}; }

RectI bar_strip_part(const Layout& l, BarRange r, int64_t length) {
  const RectI s = bar_strip(l);
  const int64_t span = r.to - r.from, rest = length - span;
  const int w = length > 0 ? std::max(8, int(std::lround(double(s.w()) * double(span) / double(length)))) : s.w();
  const int x = s.l + (rest > 0 ? int(std::lround(double(s.w() - w) * double(r.from) / double(rest))) : 0);
  return {x, s.t - 1, x + w, s.b + 1};
}

void make_room_for_long(Layout& l, int64_t length) {
  if (bar_zooms(length) && l.stage.b > l.seek.b) l.seek.t -= 2, l.seek.b -= 2;  // the strip fits in the stage too
  if (const int w = text_w(17); length >= 3'600'000 && l.clip_time.w() < w) {
    l.clip_time.r = l.clip_time.l + w;
    l.seek.l = l.clip_time.r + 9;
  }
}

void make_room_for_sessions(Layout& l, int row) {
  constexpr int kGap = 11;
  RectI& r = l.group[size_t(row)];
  l.sessions_rule = {r.l + 2, r.t + 4, r.r, r.t + 5};
  r.t += kGap, r.b += kGap;
  l.games_list.b = std::max(l.games_list.b, r.b);
}

void make_room_for_themes(Layout& l) {
  const int by = l.theme_button.l - l.theme[0].l;
  for (RectI& r : l.pages) r.l -= by, r.r -= by;
}

Layout layout(Page page, const std::vector<int>& fps_values, const std::array<size_t, kHotkeyActionCount>& key_chars,
              bool open, Size large) {
  Layout l{};
  l.header = {11, 11, 793, kHeaderBottom};
  l.wordmark = {22, 17, 100, 48};
  l.tagline = line(113, 17, 393);  // 40 characters, and a second line under it
  l.pages = {button(405, 22, 466), button(466, 22, 568), button(568, 22, 617), button(617, 22, 708)};
  for (int i = 0; i < kThemeCount - 1; ++i) l.theme[size_t(i)] = {582 + 22 * i, 15, 582 + 22 * i + kArchW, 15 + kArchH};
  l.theme_shown = {730, 15, 730 + kArchW, 15 + kArchH};
  l.theme_arrow = {717, 20, 723, 34};
  l.theme_button = {714, l.theme_shown.t, l.theme_shown.r, l.theme_shown.b};
  l.close = {789 - kCross, 15, 789, 15 + kCross};
  for (const auto& [a, b] : {std::pair{22, 182}, {190, 464}, {472, 782}}) l.rules.push_back({a, 48, b, 49});
  if (open && large.w > 0 && page != Page::Shots) {
    large_page(l, large);
    return l;
  }
  if (page == Page::Shots) {
    if (open) shot_page(l);
    else shots_page(l);
    return l;
  }
  if (page == Page::Clips && !open) {
    grid_page(l);
    return l;
  }
  for (const auto& [a, b] : {std::pair{22, 296}, {304, 594}, {602, 782}}) l.rules.push_back({a, 461, b, 462});

  l.screen = {22, 55, 782, 455};
  l.stage = {31, 84, 635, 446};
  recent_clips(l);
  if (page == Page::Clips) {
    player_page(l);
    return l;
  }
  if (open) last_clip_view(l);
  else controls(l);
  if (page == Page::Capture) capture_page(l, fps_values);
  else replay_page(l, key_chars);
  return l;
}

Size large_room(float scale, int work_w, int work_h) {
  constexpr int kLeastH = 400;
  return {std::max(kW, int(float(work_w) / scale)), std::max(kLeastH, int(float(work_h) / scale))};
}

float fit_scale(float dpi_scale, int work_w) {
  return work_w > 0 ? std::min(dpi_scale, float(work_w) / float(kW)) : dpi_scale;
}

static int list_w(RectI button, size_t widest_chars) {
  return std::min(std::max(button.w(), text_w(widest_chars) + 14), kInner.w());
}
Popup list_popup_under(const Layout&, RectI button, int rows, size_t widest_chars) {
  return place(button, button.l, list_w(button, widest_chars), 2, std::max(rows, 0));
}
Popup list_popup_over(const Layout&, RectI button, int rows, size_t widest_chars) {
  return place(button, button.l, list_w(button, widest_chars), 2, std::max(rows, 0), true);
}

Popup position_popup(const Layout& l) { return place(l.camera_pos.all, l.camera_pos.all.l, 242, 2 + 135, 4); }

RectI camera_test_popup(const Layout& l, CameraAspect a) {
  const int h = a == CameraAspect::Wide ? 135 : a == CameraAspect::Standard ? 180 : 240;
  return place(l.camera_test, l.camera_test.r - 242, 242, 2 + h + 16, 0).rect;
}

}  // namespace javil::panel
