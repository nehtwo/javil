#include <algorithm>
#include <string>

#include "check.h"
#include "core/format.h"
#include "core/panel_ctl.h"
#include "core/panel_layout.h"
#include "core/pixelart.h"

using namespace javil;
namespace p = javil::panel;

namespace {

const std::vector<int> kFps{24, 30, 60, 120};
const std::array<size_t, 9> kKeys{11, 11, 11, 11, 5, 11, 13, 11, 11};
constexpr RectI kFrame{11, 11, 793, 665};  // inside the inner frame line

bool inside(RectI in, RectI out) { return in.l >= out.l && in.t >= out.t && in.r <= out.r && in.b <= out.b; }
bool overlap(RectI a, RectI b) { return a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b; }
p::Layout lay(p::Page page) { return p::layout(page, kFps, kKeys); }

}  // namespace

TEST(panel_layout_fixed_places) {
  for (p::Page page : {p::Page::Capture, p::Page::ReplayKeys}) {
    const p::Layout l = lay(page);
    CHECK(l.stage == (RectI{31, 84, 635, 446}));
    CHECK(l.close == (RectI{760, 15, 789, 44}));  // as far from the frame above and beside it as from the rule below
    CHECK(l.screen == (RectI{22, 55, 782, 455}));
    CHECK(l.wordmark == (RectI{22, 17, 100, 48}));
    CHECK(l.close.w() == kCross && l.close.h() == kCross && l.close.b < 48);
    CHECK(l.pages[0].r == l.pages[1].l && l.pages[1].r == 491 && l.tagline.r + 3 < l.pages[0].l);
    // The chosen theme's arch and the arrow before it keep their place; the others open to their left.
    CHECK(l.theme_shown == (RectI{730, 15, 747, 39}));
    CHECK(l.theme_shown.r + 3 < l.close.l);  // its ring stays clear of the cross
    CHECK(inside(l.theme_shown, l.theme_button) && inside(l.theme_arrow, l.theme_button));
    CHECK(l.theme_arrow.r + 3 < l.theme_shown.l);
    CHECK_EQ(l.theme.size(), size_t(kThemeCount - 1));
    for (size_t i = 1; i < l.theme.size(); ++i) CHECK(l.theme[i - 1].r + 3 < l.theme[i].l);
    for (RectI r : l.theme) CHECK(!overlap(r, l.theme_button) && r.t == 15 && r.w() == kArchW && r.h() == kArchH);
    CHECK(l.theme_name.r + 3 < l.theme[0].l && l.theme_name.l > l.pages[1].r);
    CHECK(l.theme_name.w() >= p::text_w(11));  // BLUE SCREEN
  }
  CHECK_EQ(p::text_w(10), 70);
}

TEST(panel_layout_controls_inside_and_apart) {
  for (p::Page page : {p::Page::Capture, p::Page::ReplayKeys}) {
    const p::Layout l = lay(page);
    const auto rects = p::control_rects(l, p::kReplayRows, ReplayMode::Games);
    for (size_t i = 0; i < rects.size(); ++i) {
      CHECK(inside(rects[i].rect, kFrame));
      for (size_t j = i + 1; j < rects.size(); ++j) {
        const bool list = rects[i].ref.ctl == p::kCtlReplayRemove && rects[j].ref.ctl == p::kCtlReplayList;
        if (!list) CHECK(!overlap(rects[i].rect, rects[j].rect));  // a row lies under its own X
      }
    }
  }
}

TEST(panel_layout_other_page_is_empty) {
  const p::Layout c = lay(p::Page::Capture), r = lay(p::Page::ReplayKeys);
  for (RectI x : {c.replay, c.replay_list, c.key_box[0], c.key_message, c.replay_slider, c.replay_mode[1], c.replay_add})
    CHECK(x.w() == 0 && x.h() == 0);
  for (RectI x : {r.res.all, r.bitrate, r.mic, r.camera_pos.all, r.change, r.sound[4], r.encoder[0], r.listen})
    CHECK(x.w() == 0 && x.h() == 0);
  CHECK(r.fps.empty());
}

TEST(panel_layout_frame_rates_fill_the_column) {
  for (const std::vector<int>& v : {kFps, std::vector<int>{30, 60}, std::vector<int>{24, 30, 60, 120, 144},
                                    std::vector<int>{24, 30, 60, 90, 120, 144, 240}}) {
    const p::Layout l = p::layout(p::Page::Capture, v, kKeys);
    CHECK_EQ(l.fps.size(), v.size());
    CHECK_EQ(l.fps.front().l, 22);
    CHECK_EQ(l.fps.back().r, 198);
    for (size_t i = 0; i < v.size(); ++i) {
      if (i) CHECK_EQ(l.fps[i].l, l.fps[i - 1].r);
      CHECK(l.fps[i].w() >= p::text_w(std::to_wstring(v[i]).size()) + 3);
    }
  }
}

TEST(panel_layout_segment_labels_fit) {
  const p::Layout c = lay(p::Page::Capture), r = lay(p::Page::ReplayKeys);
  auto fits = [](RectI x, size_t chars) { return x.w() >= p::text_w(chars) + 3; };
  CHECK(fits(c.pages[0], 7) && fits(c.pages[1], 13));
  CHECK(fits(c.encoder[0], 3) && fits(c.encoder[1], 3));
  for (RectI x : c.camera_aspect) CHECK(fits(x, 4));
  for (RectI x : c.camera_size) CHECK(fits(x, 6));
  for (RectI x : r.replay_mode) CHECK(fits(x, 7));
  for (RectI x : r.replay_minutes) CHECK(fits(x, 6));
  CHECK(fits(c.mic_test, 4) && fits(c.listen, 6) && fits(c.change, 6) && fits(r.replay_refresh, 10) && fits(r.replay_add, 8));
}

TEST(panel_layout_steppers) {
  const p::Layout l = lay(p::Page::Capture);
  for (const p::StepperRects& s : {l.res, l.mic_device, l.camera_device, l.camera_res, l.camera_pos}) {
    CHECK(s.prev.l == s.all.l && s.prev.r == s.name.l && s.name.r == s.next.l && s.next.r == s.all.r);
    CHECK_EQ(s.all.h(), 16);
    CHECK(s.prev.w() >= 14 && s.next.w() >= 14);
  }
  CHECK(l.res.name.w() >= p::text_w(8));          // ORIGINAL
  CHECK(l.camera_res.name.w() >= p::text_w(11));  // 1920 x 1080
  CHECK(l.camera_pos.name.w() >= p::text_w(12));  // BOTTOM RIGHT
  CHECK(l.mic_device.name.w() >= p::text_w(p::kDeviceChars) && l.camera_device.name.w() >= p::text_w(p::kDeviceChars));
  CHECK(l.picker.w() >= p::text_w(p::kPickerChars) + 6);
  CHECK(l.save_path.w() >= p::text_w(p::kPathChars));
}

TEST(panel_layout_keybinds) {
  std::array<size_t, 9> keys = kKeys;
  keys[1] = 18;  // CTRL+ALT+SHIFT+F12
  const p::Layout l = p::layout(p::Page::ReplayKeys, kFps, keys);
  for (int i = 0; i < 9; ++i) {
    CHECK_EQ(l.key_box[size_t(i)].r, 782);
    CHECK(l.key_box[size_t(i)].w() >= 89);
    CHECK(l.key_box[size_t(i)].w() >= p::text_w(keys[size_t(i)]) + 6);
    CHECK(l.key_label[size_t(i)].r + 2 <= l.key_box[size_t(i)].l);
    if (i) CHECK_EQ(l.key_box[size_t(i)].t - l.key_box[size_t(i - 1)].t, 16);
  }
  CHECK(l.key_label[1].w() >= p::text_w(21));  // RECORD DESKTOP REGION
  // A key too long for the box does not push it over its label.
  keys[1] = 40;
  const p::Layout w = p::layout(p::Page::ReplayKeys, kFps, keys);
  CHECK(w.key_label[1].l + p::text_w(21) + 2 <= w.key_box[1].l);
  CHECK(w.key_box[1].w() >= p::text_w(p::kKeyChars) + 6);
}

TEST(panel_layout_messages_fit_two_lines) {
  const p::Layout r = lay(p::Page::ReplayKeys);
  CHECK(r.key_message.h() >= 28 && r.key_message.t > r.key_box[8].b);
  const size_t cols = size_t(r.key_message.w() / 7);
  for (const wchar_t* m : {L"JAVIL IS NOT RUNNING. KEY SAVED, ACTIVE ON NEXT START.", L"RECORD DESKTOP REGION: IN USE BY ANOTHER APP. PICK ANOTHER.",
                           L"JAVIL DID NOT ANSWER. KEY NOT SAVED. TRY AGAIN.", L"ANOTHER APP ALSO USES THIS KEY. BOTH MAY REACT."})
    CHECK(wrap_words(m, cols).size() <= 2);
  CHECK(r.mic_message.h() >= 28);
  CHECK(wrap_words(L"BLOCKED: WINDOWS PRIVACY", size_t(r.mic_message.w() / 7)).size() == 2);
}

TEST(panel_layout_readouts_right_of_the_stage) {
  const p::Layout l = lay(p::Page::Capture);
  std::vector<RectI> v{l.ro_fps, l.mic_level, l.meter, l.replay_kept, l.replay_bar, l.mic_message};
  v.insert(v.end(), l.ro_row.begin(), l.ro_row.end());
  v.insert(v.end(), l.ro_state.begin(), l.ro_state.end());
  v.insert(v.end(), l.ro_more.begin(), l.ro_more.end());
  for (size_t i = 0; i < v.size(); ++i) {
    CHECK(inside(v[i], l.screen));
    CHECK(v[i].l > l.stage.r);
    for (size_t j = i + 1; j < v.size(); ++j) CHECK(!overlap(v[i], v[j]));
  }
  CHECK(inside(l.stage, l.screen));
  CHECK(l.saved.b < l.stage.t && l.saved.t >= l.screen.t);
  CHECK(l.ro_more[0].t > l.replay_bar.b);
}

TEST(panel_layout_game_title_is_in_the_stage) {
  const p::Layout l = lay(p::Page::Capture);
  for (RectI r : {l.playing_head, l.playing, l.no_game}) CHECK(inside(r, l.stage));
  CHECK(!overlap(l.playing_head, l.playing));
  CHECK(l.playing.h() == 24 && l.playing.w() >= 2 * p::text_w(p::kPlayingChars));  // twice the usual size
  CHECK(p::kPlayingChars >= 40);
}

TEST(panel_layout_game_rows) {
  const p::Layout l = lay(p::Page::ReplayKeys);
  for (int i = 0; i < p::kReplayRows; ++i) {
    const auto& r = l.replay_rows[size_t(i)];
    CHECK(inside(r.row, l.replay_list));
    CHECK(inside(r.name, r.row) && inside(r.source, r.row) && inside(r.remove, r.row));
    CHECK(r.name.r <= r.source.l && r.source.r <= r.remove.l);
    CHECK(r.name.w() >= p::text_w(p::kGameNameChars));
    if (i) CHECK_EQ(r.row.t, l.replay_rows[size_t(i - 1)].row.b);
  }
  CHECK(l.replay_list.b < l.replay_refresh.t);
}

TEST(panel_popups_stay_inside) {
  const p::Layout c = lay(p::Page::Capture);
  for (RectI b : {c.res.all, c.mic_device.all, c.camera_device.all, c.camera_res.all, c.camera_pos.all, c.picker}) {
    for (int rows : {1, 3, 6, 12, 200}) {
      const p::Popup q = p::list_popup_under(c, b, rows, 40);
      CHECK(inside(q.rect, kFrame));
      CHECK(q.rows > 0 && q.rows <= rows);
      CHECK_EQ(q.rect.h(), q.rows * p::kPopupRow + 2);
      CHECK(!overlap(q.rect, b));
      CHECK(q.rect.w() >= p::text_w(40) + 10);
      if (rows <= 12) CHECK_EQ(q.rows, rows);
    }
    CHECK(p::list_popup_under(c, b, 3, 40).rect.w() >= p::text_w(40) + 12);  // a 1 px border and 5 px each side
    CHECK_EQ(p::list_popup_under(c, b, 3, 4).rect.w(), b.w());  // never narrower than its button
  }
  const p::Popup under = p::list_popup_under(c, c.res.all, 6, 8);
  CHECK_EQ(under.rect.t, c.res.all.b + 3);
  CHECK_EQ(under.rect.l, c.res.all.l);
}

TEST(panel_camera_popups) {
  const p::Layout c = lay(p::Page::Capture);
  const p::Popup q = p::position_popup(c);
  CHECK(inside(q.rect, kFrame) && !overlap(q.rect, c.camera_pos.all));
  CHECK_EQ(q.rows, 4);
  CHECK_EQ(q.rect.w(), 242);
  CHECK_EQ(q.rect.h(), 2 + 135 + 4 * p::kPopupRow);
  const int heights[3] = {135, 180, 240};
  const CameraAspect as[3] = {CameraAspect::Wide, CameraAspect::Standard, CameraAspect::Square};
  for (int i = 0; i < 3; ++i) {
    const RectI t = p::camera_test_popup(c, as[i]);
    CHECK(inside(t, kFrame) && !overlap(t, c.camera_test));
    CHECK_EQ(t.w(), 242);
    CHECK_EQ(t.h(), 2 + heights[i] + 16);
  }
}
