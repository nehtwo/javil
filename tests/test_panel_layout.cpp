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
const std::array<size_t, 10> kKeys{11, 11, 11, 11, 5, 11, 13, 11, 11, 11};
constexpr RectI kFrame{11, 11, 793, 665};  // inside the inner frame line

bool inside(RectI in, RectI out) { return in.l >= out.l && in.t >= out.t && in.r <= out.r && in.b <= out.b; }
bool overlap(RectI a, RectI b) { return a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b; }
p::Layout lay(p::Page page, bool clip_open = false) { return p::layout(page, kFps, kKeys, clip_open); }
p::Layout large(p::Page page, Size room) { return p::layout(page, kFps, kKeys, true, room); }
TEST(panel_layout_larger_icon_is_over_the_picture) {
  const RectI video{32, 85, 634, 393};
  CHECK(p::larger_icon(video, {2560, 1440}) == (RectI{576, 362, 599, 385}));  // 548 wide, in the middle
  CHECK(p::larger_icon(video, {1080, 1920}) == (RectI{389, 362, 412, 385}));
  CHECK(p::larger_icon(video, {3440, 1440}) == (RectI{603, 334, 626, 357}));  // 252 high
  // Not known yet, or too narrow to hold it: the place for the picture.
  for (Size s : {Size{}, Size{100, 2000}}) CHECK(p::larger_icon(video, s) == (RectI{603, 362, 626, 385}));
}

// Over the picture's bottom right corner, and clear of the crop box's own corner there.
bool in_the_corner(const p::Layout& l) {
  const RectI r = l.clip_larger;
  return r.w() == r.h() && r.w() >= 20 && inside(r, l.video) && l.video.r - r.r == 8 && l.video.b - r.b == 8;
}
constexpr p::ClipsShown kGrid{false, 0, p::kGroupRows, p::kGridCells, 0}, kPlayer{true, p::kRecentClips, 0, 0, p::kTrackRows, true, true, 0.25f, 0.75f},
    kBeside{false, p::kRecentClips, 0, 0, 0}, kShots{.shots = p::kGridCells}, kShot{.shot = true},
    kLast{.open = true, .recent = p::kRecentClips, .tracks = p::kTrackRows, .edits = true, .crop = true, .from = 0.25f, .to = 0.75f, .custom = true};

}  // namespace

TEST(panel_layout_fixed_places) {
  for (p::Page page : {p::Page::Capture, p::Page::ReplayKeys, p::Page::Clips, p::Page::Shots}) {
    const p::Layout l = lay(page);
    CHECK(l.close == (RectI{760, 15, 789, 44}));  // as far from the frame above and beside it as from the rule below
    CHECK(l.wordmark == (RectI{22, 17, 100, 48}));
    CHECK(l.close.w() == kCross && l.close.h() == kCross && l.close.b < 48);
    for (size_t i = 1; i < l.pages.size(); ++i) CHECK_EQ(l.pages[i - 1].r, l.pages[i].l);
    CHECK(l.pages[0].l == 405 && l.pages[3].r == 708 && l.pages[3].r + 3 < l.theme_arrow.l && l.pages[0].b < 48);
    CHECK(l.tagline.l == 113 && l.tagline.r == 393 && l.tagline.r + 3 < l.pages[0].l);
    // The chosen theme's arch and the arrow before it keep their place; the others open to their left.
    CHECK(l.theme_shown == (RectI{730, 15, 747, 39}));
    CHECK(l.theme_shown.r + 3 < l.close.l);  // its ring stays clear of the cross
    CHECK(inside(l.theme_shown, l.theme_button) && inside(l.theme_arrow, l.theme_button));
    CHECK(l.theme_arrow.r + 3 < l.theme_shown.l);
    CHECK_EQ(l.theme.size(), size_t(kThemeCount - 1));
    for (size_t i = 1; i < l.theme.size(); ++i) CHECK(l.theme[i - 1].r + 3 < l.theme[i].l);
    for (RectI r : l.theme) CHECK(!overlap(r, l.theme_button) && r.t == 15 && r.w() == kArchW && r.h() == kArchH);
    // While the others are open, the tabs make room over the quote.
    p::Layout open = l;
    p::make_room_for_themes(open);
    CHECK(open.pages[3].r + 3 < l.theme[0].l && open.pages[0].l > l.wordmark.r + 3);
    for (size_t i = 0; i < 4; ++i) CHECK(open.pages[i].w() == l.pages[i].w() && open.pages[i].t == l.pages[i].t);
  }
  for (const p::Layout& l : {lay(p::Page::Capture), lay(p::Page::ReplayKeys), lay(p::Page::Clips, true)}) {
    CHECK(l.stage == (RectI{31, 84, 635, 446}));
    CHECK(l.screen == (RectI{22, 55, 782, 455}));
  }
  CHECK_EQ(p::text_w(10), 70);
}

TEST(panel_layout_recent_clips) {
  for (const p::Layout& l : {lay(p::Page::Capture), lay(p::Page::ReplayKeys), lay(p::Page::Clips, true)}) {
    for (int i = 0; i < p::kRecentClips; ++i) {
      const p::ClipRects& c = l.recent[size_t(i)];
      CHECK(c.picture == (RectI{648, 80 + 86 * i, 769, 149 + 86 * i}));
      CHECK(inside(c.picture, l.screen) && inside(c.line1, l.screen) && c.line2.w() == 0);
      CHECK(inside(c.picture, c.all) && inside(c.line1, c.all) && !overlap(c.picture, c.line1));
      CHECK(c.line1.w() >= p::text_w(17));  // TODAY 21:14 12:05
      if (i) CHECK(!overlap(c.all, l.recent[size_t(i - 1)].all));
    }
    CHECK(l.all_clips == (RectI{644, 428, 774, 444}));
    CHECK(l.recent_head.b <= l.recent[0].all.t && l.recent[3].all.b <= l.all_clips.t && l.recent_head.l > l.stage.r);
  }
  CHECK(lay(p::Page::Clips).recent[0].picture.w() == 0 && lay(p::Page::Clips).all_clips.w() == 0);
}

TEST(panel_layout_clip_grid) {
  const p::Layout l = lay(p::Page::Clips);
  CHECK(l.video.w() == 0 && l.stage.w() == 0 && l.track[0].w() == 0);
  for (int i = 0; i < p::kGridCells; ++i) {
    const p::ClipRects& c = l.cell[size_t(i)];
    const int x = 144 * (i % p::kGridCols), y = 140 * (i / p::kGridCols);
    CHECK(c.picture == (RectI{200 + x, 88 + y, 336 + x, 166 + y}));
    CHECK(inside(c.all, l.screen) && inside(c.picture, c.all) && inside(c.line1, c.all) && inside(c.line2, c.all));
    CHECK(c.line1.b == c.line2.t && c.picture.b < c.line1.t);
    CHECK(c.line1.w() >= p::text_w(19));  // TODAY 21:14 1:02:05
    const RectI del = p::cell_delete(c);
    CHECK(del == (RectI{c.picture.r - 58, c.picture.t + 3, c.picture.r - 3, c.picture.t + 19}));
    CHECK(del.l - 3 > c.picture.l + 5 + p::text_w(8));  // clear of 1:02:05, where it plays
    for (int j = 0; j < i; ++j) CHECK(!overlap(c.all, l.cell[size_t(j)].all));
  }
  for (int i = 0; i < p::kGroupRows; ++i) {
    CHECK(inside(l.group[size_t(i)], l.screen) && l.group[size_t(i)].r < l.games_rule.l);
    CHECK(l.group[size_t(i)].w() >= p::text_w(19) + 6);
    if (i) CHECK_EQ(l.group[size_t(i)].t - l.group[size_t(i - 1)].t, 20);
  }
  CHECK(l.group[p::kGroupRows - 1].b < l.disk_lines.t && l.disk_lines.h() == 28 && l.disk_lines.b < l.open_folder.t);
  CHECK(l.open_folder.b < l.screen.b && l.games_rule.r < l.cell[0].all.l && l.grid_range.b <= l.cell[0].all.t);
}

TEST(panel_layout_shots) {
  const p::Layout c = lay(p::Page::Clips), l = lay(p::Page::Shots), one = lay(p::Page::Shots, true);
  for (int i = 0; i < p::kGridCells; ++i) CHECK(l.cell[size_t(i)].all == c.cell[size_t(i)].all);  // the same grid
  CHECK(l.screen == c.screen && l.open_folder == c.open_folder && l.group[2] == c.group[2] && l.group[3].w() == 0);
  CHECK(l.keep_copied.w() == 16 + p::text_w(16) && l.keep_copied.t > l.group[2].b && l.keep_copied.b < l.disk_lines.t);
  CHECK(l.keep_copied.r < l.games_rule.l && c.keep_copied.w() == 0 && one.keep_copied.w() == 0);
  CHECK(l.recent[0].all.w() == 0 && one.recent[0].all.w() == 0 && one.cell[0].all.w() == 0 && l.shot.w() == 0);
  CHECK(one.screen == c.screen && inside(one.shot, one.screen) && one.shot.w() > 700 && one.shot.h() > 540);
  CHECK(one.shot_line.r < one.shot_copy.l && one.shot_copy.r < one.shot_folder.l && one.shot_folder.r < one.shot_delete.l &&
        one.shot_delete.r < one.shot_close.l && one.shot_line.w() >= p::text_w(45));
  for (RectI r : {one.shot_line, one.shot_copy, one.shot_folder, one.shot_delete, one.shot_close})
    CHECK(inside(r, one.screen) && r.b < one.shot.t);
}

TEST(panel_layout_player) {
  const p::Layout l = lay(p::Page::Clips, true);
  CHECK(l.cell[0].picture.w() == 0 && l.group[0].w() == 0);
  CHECK(l.video == (RectI{32, 85, 634, 423}) && inside(l.video, l.stage));
  for (RectI r : {l.play, l.clip_time, l.seek}) CHECK(inside(r, l.stage) && r.t >= l.video.b);
  CHECK(l.play.r < l.clip_time.l && l.clip_time.r < l.seek.l);
  CHECK(l.clip_time.w() >= p::text_w(13));  // 12:05 / 15:00
  CHECK(l.keeps.l >= p::trim_handle(l, 1, true).r && inside(l.keeps, l.stage) && l.keeps.w() >= p::text_w(13));  // KEEPS 1:02:05
  for (float at : {0.0f, 0.5f, 1.0f})
    for (bool end : {false, true}) {
      const RectI h = p::trim_handle(l, at, end);
      CHECK(inside(h, l.stage) && h.l >= l.clip_time.r && h.t >= l.video.b && h.w() == 6);
      CHECK_EQ(end ? h.l : h.r, l.seek.l + int(float(l.seek.w()) * at));
    }
  CHECK(l.play.w() >= p::text_w(5) + 6 && l.clip_folder.w() >= p::text_w(6) + 6 && l.clip_delete.w() >= p::text_w(6) + 6);
  CHECK(in_the_corner(l) && l.clip_line.r < l.clip_copy.l);
  CHECK(l.clip_copy.r < l.clip_folder.l && l.clip_copy.w() >= p::text_w(4) + 6 && l.clip_folder.r < l.clip_delete.l && l.clip_delete.r < l.clip_close.l);
  for (RectI r : {l.clip_line, l.clip_copy, l.clip_folder, l.clip_delete, l.clip_close}) CHECK(inside(r, l.screen) && r.b < l.stage.t);
  for (int i = 0; i < p::kTrackRows; ++i) {
    const RectI r = l.track[size_t(i)];
    CHECK(inside(r, kFrame) && r.t > l.tracks_head.b && r.w() >= 16 + p::text_w(p::kTrackChars) + 6 + p::text_w(6));
    if (i) CHECK(!overlap(r, l.track[size_t(i - 1)]));
  }
}

TEST(panel_layout_last_clip) {
  for (p::Page page : {p::Page::Capture, p::Page::ReplayKeys}) {
    const p::Layout l = lay(page, true), closed = lay(page);
    CHECK(l.record.w() == 0 && l.save_replay.w() == 0 && l.last_clip.w() == 0 && l.playing.w() == 0 && l.status.w() == 0);
    CHECK(l.clip_copy.w() == 0 && l.clip_folder.w() == 0 && l.track[0].w() == 0 && l.crop[0].w() == 0 && l.save_as[0].w() == 0);
    CHECK(l.res.all == closed.res.all && l.key_box[3] == closed.key_box[3] && l.recent[2].all == closed.recent[2].all);  // the rest stays
    const RectI room{31, 58, 636, 452};
    CHECK(inside(l.video, l.stage) && l.video.h() >= 300);
    for (RectI r : {l.clip_line, l.clip_delete, l.clip_close, l.size_slider}) CHECK(inside(r, room) && r.b < l.stage.t);
    for (RectI r : {l.play, l.clip_time, l.seek, l.keeps}) CHECK(inside(r, room) && r.t > l.stage.b && r.b < l.last_crop.all.t);
    const RectI tools[] = {l.last_crop_label, l.last_crop.all, l.last_size_label, l.last_size.all, l.last_sound, l.save_undo, l.save_clip};
    for (size_t i = 0; i < std::size(tools); ++i) CHECK(inside(tools[i], room) && (!i || tools[i - 1].r < tools[i].l));
    CHECK(l.clip_line.r < l.clip_delete.l && l.clip_delete.r < l.clip_close.l && l.size_slider.r < l.clip_delete.l);
    CHECK(in_the_corner(l));
    CHECK(l.size_slider.l - l.clip_line.l >= p::text_w(44));  // LAST CLIP   24 DEC 2026 21:14   NEW 19.2 MB
    CHECK(l.last_crop.name.w() >= p::text_w(4) && l.last_size.name.w() >= p::text_w(11));
    CHECK(l.last_sound.w() >= p::text_w(9) + 6 && l.save_undo.w() >= p::text_w(6) + 6 && l.save_clip.w() >= p::text_w(13) + 6);
    CHECK(l.keeps.l >= p::trim_handle(l, 1, true).r && l.keeps.w() >= p::text_w(13));
    for (RectI b : {l.last_crop.all, l.last_size.all, l.last_sound}) {  // the lists open over the picture, not the settings
      const p::Popup q = p::list_popup_over(l, b, 9, 20);
      CHECK(q.rows == 9 && q.rect.b < b.t && inside(q.rect, kFrame));
    }
  }
  CHECK(lay(p::Page::Clips, true).last_sound.w() == 0);
}

TEST(panel_layout_clip_tools) {
  const p::Layout l = lay(p::Page::Clips, true);
  const RectI column[] = {{22, 469, 198, 660}, {218, 469, 394, 660}, {414, 469, 590, 660}, {610, 469, 782, 660}};
  const auto in = [&](int c, RectI r) { CHECK(r.w() > 0 && inside(r, column[c])); };
  for (RectI r : l.track) in(0, r);
  std::vector<RectI> crop{l.crop_head, l.crop_size, l.crop_text[0], l.crop_text[1]},
      size{l.size_head, l.size_bytes, l.size_slider, l.size_picture, l.size_text[0], l.size_text[1]},
      save{l.save_head, l.save_length, l.save_tracks, l.save_size, l.save_clip, l.save_undo, l.save_text[0], l.save_text[1]};
  crop.insert(crop.end(), l.crop.begin(), l.crop.end());
  size.insert(size.end(), l.save_as.begin(), l.save_as.end());
  int c = 1;
  for (const auto* col : {&crop, &size, &save}) {
    for (size_t i = 0; i < col->size(); ++i) {
      in(c, (*col)[i]);
      for (size_t k = i + 1; k < col->size(); ++k) CHECK(!overlap((*col)[i], (*col)[k]));
    }
    ++c;
  }
  for (RectI r : {l.crop_text[0], l.size_text[0], l.save_text[0]}) CHECK(r.w() >= p::text_w(24));
  CHECK(l.crop[0].r == l.crop[1].l && l.crop[3].r == l.crop[4].l && l.save_as[0].r == l.save_as[1].l);
  CHECK(l.save_as[2].w() == l.save_as[1].r - l.save_as[0].l && l.save_clip.h() > l.save_undo.h());
  int upright = 0;
  for (RectI r : l.rules) upright += r.w() == 1;
  CHECK_EQ(upright, 3);
}

TEST(panel_layout_controls_inside_and_apart) {
  const std::pair<p::Layout, p::ClipsShown> all[] = {{lay(p::Page::Capture), kBeside},
                                                     {lay(p::Page::ReplayKeys), kBeside},
                                                     {lay(p::Page::Clips), kGrid},
                                                     {lay(p::Page::Clips, true), kPlayer},
                                                     {lay(p::Page::Shots), kShots},
                                                     {lay(p::Page::Shots, true), kShot},
                                                     {lay(p::Page::Capture, true), kLast},
                                                     {lay(p::Page::ReplayKeys, true), kLast}};
  for (const auto& [l, clips] : all) {
    const auto rects = p::control_rects(l, p::kReplayRows, ReplayMode::Games, -1, clips);
    for (size_t i = 0; i < rects.size(); ++i) {
      CHECK(inside(rects[i].rect, kFrame));
      for (size_t j = i + 1; j < rects.size(); ++j) {
        const bool list = (rects[i].ref.ctl == p::kCtlReplayRemove && rects[j].ref.ctl == p::kCtlReplayList) ||
                          (rects[i].ref.ctl == p::kCtlCellDelete && rects[j].ref.ctl == p::kCtlClipGrid) ||
                          (rects[i].ref.ctl == p::kCtlShotCellDelete && rects[j].ref.ctl == p::kCtlShotGrid) ||
                          ((rects[i].ref.ctl == p::kCtlTrimFrom || rects[i].ref.ctl == p::kCtlTrimTo) &&
                           rects[j].ref.ctl == p::kCtlSeek) ||
                          (rects[i].ref.ctl == p::kCtlClipLarger && rects[j].ref.ctl == p::kCtlCropBox);
        if (!list) CHECK(!overlap(rects[i].rect, rects[j].rect));  // a row or a clip lies under its own X or DELETE, the bar under the handles, the crop box under the icon
      }
    }
  }
}

// The open clip as large as the monitor: nothing but the clip, its bar from edge to edge.
TEST(panel_layout_large_player) {
  constexpr p::ClipsShown kLarge{.open = true, .recent = p::kRecentClips, .tracks = p::kTrackRows, .edits = true, .crop = true, .from = 0.25f, .to = 0.75f, .large = true};
  for (const Size room : {Size{p::kW, 400}, Size{1280, 690}, Size{1920, 1040}, Size{3440, 1400}})
    for (p::Page page : {p::Page::Clips, p::Page::Capture, p::Page::ReplayKeys}) {
      const p::Layout l = large(page, room), was = lay(page, true);
      CHECK(l.size == room && was.size == (Size{p::kW, p::kH}));
      const RectI frame{11, 11, room.w - 11, room.h - 11};
      CHECK(inside(l.screen, frame) && l.screen.t == was.screen.t);
      CHECK(inside(l.stage, l.screen) && inside(l.video, l.stage) && l.video.w() >= room.w - 64 && l.video.h() > 200);
      CHECK(l.seek.w() >= room.w - 80 && l.seek.h() > was.seek.h());
      for (bool end : {false, true}) CHECK(inside(p::trim_handle(l, end ? 1.0f : 0.0f, end), l.screen));
      const RectI top[] = {l.clip_line, l.clip_copy, l.clip_folder, l.clip_delete, l.clip_close};
      for (size_t i = 0; i < std::size(top); ++i) CHECK(inside(top[i], l.screen) && top[i].b < l.stage.t && (!i || top[i - 1].r < top[i].l));
      CHECK(l.clip_line.w() >= p::text_w(44) && in_the_corner(l));
      const RectI under[] = {l.play, l.clip_time, l.keeps, l.save_undo, l.save_clip};
      for (size_t i = 0; i < std::size(under); ++i)
        CHECK(inside(under[i], l.screen) && under[i].t >= p::trim_handle(l, 0, false).b && (!i || under[i - 1].r < under[i].l));
      CHECK(l.seek.t - 2 >= l.stage.b);
      // The header keeps its shape, at the right edge.
      const int by = room.w - p::kW;
      CHECK(l.wordmark == was.wordmark && l.close.l == was.close.l + by && l.pages[0].l == was.pages[0].l + by && l.theme_button.l == was.theme_button.l + by);
      CHECK(l.theme_shown.l == was.theme_shown.l + by && l.theme_arrow.l == was.theme_arrow.l + by && l.theme[0].l == was.theme[0].l + by);
      for (RectI r : l.rules) CHECK(inside(r, frame) && r.b <= l.screen.t);
      CHECK_EQ(l.rules.back().r, room.w - 22);
      for (RectI r : {l.recent[0].all, l.all_clips, l.track[0], l.crop[0], l.last_sound, l.res.all, l.replay, l.key_box[0], l.size_slider}) CHECK(r.w() == 0);
      const auto rects = p::control_rects(l, p::kReplayRows, ReplayMode::Games, -1, kLarge);
      for (size_t i = 0; i < rects.size(); ++i) {
        CHECK(inside(rects[i].rect, frame));
        for (size_t j = i + 1; j < rects.size(); ++j)
          CHECK(!overlap(rects[i].rect, rects[j].rect) || rects[j].ref.ctl == p::kCtlSeek ||
                (rects[i].ref.ctl == p::kCtlClipLarger && rects[j].ref.ctl == p::kCtlCropBox));
      }
    }
  // Two moments a second apart in a minute: one blot on the small bar, two crosses on the large one.
  const auto apart = [](const p::Layout& l) { return p::moment_cross(l, 21 / 60.0f).l - p::moment_cross(l, 20 / 60.0f).r; };
  CHECK(apart(lay(p::Page::Clips, true)) < 0 && apart(large(p::Page::Clips, {1280, 690})) > 0);
}

TEST(panel_large_room) {
  CHECK(p::large_room(1.0f, 1920, 1032) == (Size{1920, 1032}));
  CHECK(p::large_room(1.25f, 1920, 1032) == (Size{1536, 825}));  // never over the edge
  CHECK(p::large_room(1.5f, 2560, 1368) == (Size{1706, 912}));
  const Size least = p::large_room(1.0f, 640, 200);
  CHECK(least.w == p::kW && least.h == 400);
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
  CHECK(fits(c.pages[0], 7) && fits(c.pages[1], 13) && fits(c.pages[2], 5) && fits(c.pages[3], 11));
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
  std::array<size_t, 10> keys = kKeys;
  keys[1] = 18;  // CTRL+ALT+SHIFT+F12
  const p::Layout l = p::layout(p::Page::ReplayKeys, kFps, keys);
  for (int i = 0; i < 10; ++i) {
    CHECK_EQ(l.key_box[size_t(i)].r, 782);
    CHECK(l.key_box[size_t(i)].w() >= 89);
    CHECK(l.key_box[size_t(i)].w() >= p::text_w(keys[size_t(i)]) + 6);
    CHECK(l.key_label[size_t(i)].r + 2 <= l.key_box[size_t(i)].l);
    if (i) CHECK_EQ(l.key_box[size_t(i)].t - l.key_box[size_t(i - 1)].t, 15);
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
  CHECK(r.key_message.h() >= 28 && r.key_message.t > r.key_box[9].b);
  const size_t cols = size_t(r.key_message.w() / 7);
  for (const wchar_t* m : {L"JAVIL IS NOT RUNNING. KEY SAVED, ACTIVE ON NEXT START.", L"RECORD DESKTOP REGION: IN USE BY ANOTHER APP. PICK ANOTHER.",
                           L"JAVIL DID NOT ANSWER. KEY NOT SAVED. TRY AGAIN.", L"ANOTHER APP ALSO USES THIS KEY. BOTH MAY REACT."})
    CHECK(wrap_words(m, cols).size() <= 2);
  const p::Layout c = lay(p::Page::Capture);
  CHECK(c.mic_line == (RectI{218, 616, 394, 630}) && c.mic_bar == (RectI{287, 616, 394, 629}));
  CHECK(c.mic_line.t > c.separate.b && c.mic_line.w() >= p::text_w(24));  // BLOCKED: WINDOWS PRIVACY
  CHECK(c.mic_line.l + p::text_w(9) < c.mic_bar.l);                       // MIC LEVEL
}

TEST(panel_layout_game_title_is_in_the_stage) {
  const p::Layout l = lay(p::Page::Capture);
  CHECK(inside(l.stage, l.screen) && l.status.b < l.stage.t && l.status.t >= l.screen.t);
  for (RectI r : {l.playing_head, l.playing, l.no_game}) CHECK(inside(r, l.stage));
  CHECK(!overlap(l.playing_head, l.playing));
  CHECK(l.playing.h() == 24 && l.playing.w() >= 2 * p::text_w(p::kPlayingChars));  // twice the usual size
  CHECK(p::kPlayingChars >= 25);
  // The line over it, and the buttons beside the title.
  CHECK(l.status.r < l.last_clip.l && l.status.w() >= p::text_w(51) && inside(l.last_clip, l.screen));
  CHECK(l.last_clip.b < l.stage.t && l.last_clip.w() >= p::text_w(9) + 6);
  CHECK(l.playing.r < l.save_replay.l && l.save_replay.r < l.record.l && l.save_replay.h() == l.record.h());
  CHECK(l.save_replay.w() >= p::text_w(11) + 6 && l.record.w() >= p::text_w(12) + 6);  // SAVE REPLAY, STOP 1:02:05
  for (RectI r : {l.save_replay, l.record}) CHECK(inside(r, l.stage) && r.h() == 24);
  const p::Layout other = lay(p::Page::Clips, true), grid = lay(p::Page::Clips);
  for (const p::Layout* x : {&other, &grid}) CHECK(x->record.w() == 0 && x->save_replay.w() == 0 && x->last_clip.w() == 0);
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
  static_assert(p::kReplayRows == 3);
  CHECK(l.replay_list == (RectI{242, 487, 474, 551}));
  CHECK(l.replay_note.t == l.games_head.t && l.replay_note.r == 474);  // 1-3 OF 12
  CHECK(l.replay_note.l > l.games_head.r && l.replay_note.w() >= p::text_w(14));
  CHECK(l.replay_refresh.t == 556 && l.replay_add.t == 556);
}

TEST(panel_layout_sessions) {
  const p::Layout l = lay(p::Page::ReplayKeys);
  CHECK(l.sessions_head.t == 580 && l.sessions.t == 596 && l.sessions_label.t == 612 && l.sessions_slider.t == 626 && l.sessions_text.t == 640);
  const RectI all[] = {l.replay_refresh, l.sessions_head, l.sessions, l.sessions_label, l.sessions_slider, l.sessions_text};
  for (size_t i = 0; i < std::size(all); ++i) CHECK(inside(all[i], {242, 487, 474, 659}) && (!i || all[i - 1].b <= all[i].t));
  CHECK(l.sessions.w() >= p::text_w(20) + 16);                                                  // RECORD WHOLE SESSION
  CHECK(l.sessions_slider.w() == 232 && l.sessions_label.w() == 232);
  CHECK(l.sessions_text.w() >= p::text_w(12 + 2 + 16));  // UNDER 1 HOUR, UNDER 1 GB USED
  CHECK(lay(p::Page::Capture).sessions.w() == 0 && lay(p::Page::Clips).sessions_slider.w() == 0);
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

TEST(panel_layout_moments_on_the_bar) {
  const p::Layout l = lay(p::Page::Clips, true);
  const std::vector<int64_t> at{0, 5000, 5200, 10'000};
  const auto mid = [&](int64_t ms) { const RectI r = p::moment_cross(l, float(ms) / 10'000.0f); return (r.l + r.r) / 2; };
  CHECK_EQ(mid(0), l.seek.l);
  CHECK_EQ(mid(10'000), l.seek.r);
  constexpr BarRange all{0, 10'000};
  CHECK_EQ(p::moment_under(l, at, all, mid(5000)), 1);
  CHECK_EQ(p::moment_under(l, at, all, mid(5200)), 2);  // two that overlap: the nearer one
  CHECK_EQ(p::moment_under(l, at, all, mid(5000) - 6), 1);
  CHECK_EQ(p::moment_under(l, at, all, mid(5000) - 7), -1);
  CHECK_EQ(p::moment_under(l, {}, all, mid(5000)), -1);
  CHECK_EQ(p::moment_under(l, at, {}, mid(5000)), -1);
}

TEST(panel_layout_zoomed_bar) {
  constexpr int64_t kLong = 4 * 3'600'000;
  for (const Size room : {Size{}, Size{1280, 690}})
    for (const p::Page page : {p::Page::Clips, p::Page::Capture}) {
      const p::Layout was = room.w ? large(page, room) : lay(page, true);
      p::Layout l = was;
      p::make_room_for_long(l, 600'000);
      CHECK(l.seek == was.seek && l.clip_time == was.clip_time);
      p::make_room_for_long(l, 601'000);
      CHECK(l.seek.l == was.seek.l && l.clip_time == was.clip_time);
      p::make_room_for_long(l = was, kLong);
      CHECK(l.clip_time.w() >= p::text_w(17) && l.clip_time.l > l.play.r);  // 1:12:40 / 2:41:07
      if (!room.w) CHECK(l.seek.l > l.clip_time.r && l.seek.r == was.seek.r && l.seek.h() == was.seek.h());
      CHECK(30'000.0 / l.seek.w() < 100);  // ms a pixel, zoomed in all the way
      // Outside the stretch that shows: no handle and no cross, and none to hit.
      for (const bool end : {false, true}) CHECK(p::trim_handle(l, -0.001f, end).w() == 0 && p::trim_handle(l, 1.001f, end).w() == 0);
      CHECK(p::moment_cross(l, -0.001f).w() == 0 && p::moment_cross(l, 1.001f).w() == 0);
      CHECK_EQ(p::moment_under(l, {59'000, 91'000}, {60'000, 90'000}, l.seek.l), -1);
      CHECK_EQ(p::moment_under(l, {59'000, 90'000}, {60'000, 90'000}, l.seek.r), 1);

      const RectI strip = p::bar_strip(l), part = p::bar_strip_part(l, {0, 30'000}, kLong);
      CHECK(strip.h() == 2 && strip.l == l.seek.l && strip.r == l.seek.r && strip.t > p::trim_handle(l, 0, false).b);
      if (l.stage.b > l.seek.b) CHECK(part.b < l.stage.b);
      CHECK(part.w() == 8 && part.l == strip.l);
      CHECK_EQ(p::bar_strip_part(l, {kLong - 30'000, kLong}, kLong).r, strip.r);
      const RectI half = p::bar_strip_part(l, {kLong / 4, kLong * 3 / 4}, kLong);
      CHECK(std::abs(half.w() - strip.w() / 2) <= 1 && std::abs(half.l + half.r - strip.l - strip.r) <= 2);
      CHECK(p::bar_strip_part(l, {0, kLong}, kLong).w() == strip.w());

      const p::ClipsShown shown{.open = true, .edits = true, .from = 0, .to = 1, .large = room.w > 0, .strip = true};
      const auto rects = p::control_rects(l, 0, ReplayMode::Games, -1, shown);
      const auto on = [&](int x, int y) { return p::hit_control(rects, x, y).ctl; };
      int high = 0;
      for (int y = l.seek.t; y < strip.b + 20; ++y) high += on((strip.l + strip.r) / 2, y) == p::kCtlBarStrip;
      CHECK_EQ(high, 8);
      CHECK(on(strip.l + 9, strip.t) == p::kCtlBarStrip && on(strip.l + 9, strip.b - 1) == p::kCtlBarStrip);
      CHECK(on(strip.l + 9, l.seek.t + 3) == p::kCtlSeek && on(strip.l - 1, l.seek.b) == p::kCtlTrimFrom);
      for (const p::CtlRect& c : rects)
        CHECK(!overlap(c.rect, {strip.l, l.seek.b - 2, strip.r, l.seek.b + 6}) || c.ref.ctl == p::kCtlBarStrip || c.ref.ctl == p::kCtlSeek ||
              c.ref.ctl == p::kCtlTrimFrom || c.ref.ctl == p::kCtlTrimTo);
    }
}

TEST(panel_layout_sessions_group) {
  const p::Layout was = lay(p::Page::Clips);
  p::Layout l = was;
  CHECK_EQ(l.sessions_rule.w(), 0);
  p::make_room_for_sessions(l, 6);
  CHECK(l.group[5] == was.group[5]);
  CHECK(l.sessions_rule.t > l.group[5].b && l.sessions_rule.b < l.group[6].t && l.sessions_rule.h() == 1);
  CHECK(l.group[6].h() == was.group[6].h() && l.group[6].l == was.group[6].l);
  p::make_room_for_sessions(l = was, p::kGroupRows - 1);  // the lowest place
  CHECK(l.group[p::kGroupRows - 1].b < l.disk_lines.t && l.games_list.b >= l.group[p::kGroupRows - 1].b);
}
