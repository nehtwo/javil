#include <algorithm>
#include <set>

#include "check.h"
#include "core/panel_ctl.h"
#include "core/settings.h"

using namespace javil;
namespace p = javil::panel;

namespace {

p::Layout lay(p::Page page) { return p::layout(page, {24, 30, 60, 120}, {11, 11, 11, 11, 5, 11, 13, 11, 11}); }
bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }
int count(const std::vector<p::CtlRect>& v, int ctl) {
  return int(std::count_if(v.begin(), v.end(), [ctl](const p::CtlRect& c) { return c.ref.ctl == ctl; }));
}
struct Screen {
  p::Page page;
  p::ClipsShown clips;
};
constexpr p::ClipsShown kGrid{false, 0, 3, p::kGridCells, 0}, kPlayer{true, 4, 0, 0, p::kTrackRows, true, true, 0.25f, 0.75f}, kBeside{false, 4, 0, 0, 0},
                         kShots{.shots = p::kGridCells}, kShot{.shot = true},
                         kLast{.open = true, .recent = 4, .tracks = p::kTrackRows, .edits = true, .crop = true, .from = 0.25f, .to = 0.75f, .custom = true};
constexpr p::ClipsShown kLarge{.open = true, .recent = 4, .tracks = p::kTrackRows, .edits = true, .crop = true, .from = 0.25f, .to = 0.75f, .custom = true, .large = true};
constexpr p::ClipsShown kZoomed{.open = true, .recent = 4, .tracks = p::kTrackRows, .edits = true, .crop = true, .strip = true};
constexpr Screen kScreens[] = {
    {p::Page::Clips, kZoomed},
    {p::Page::Capture, kBeside}, {p::Page::ReplayKeys, kBeside}, {p::Page::Clips, kGrid}, {p::Page::Clips, kPlayer},
    {p::Page::Shots, kShots}, {p::Page::Shots, kShot}, {p::Page::Capture, kLast}, {p::Page::ReplayKeys, kLast}, {p::Page::Clips, kLarge}, {p::Page::Capture, kLarge}, {p::Page::ReplayKeys, kLarge}};
p::Layout lay(const Screen& s) {
  return p::layout(s.page, {24, 30, 60, 120}, {11, 11, 11, 11, 5, 11, 13, 11, 11}, s.clips.open || s.clips.shot, s.clips.large ? Size{1280, 690} : Size{});
}

}  // namespace

TEST(panel_stops_and_targets_match) {
  std::set<int> seen;
  for (const Screen& sc : kScreens) {
    const auto rects = p::control_rects(lay(sc), p::kReplayRows, ReplayMode::Games, -1, sc.clips);
    const auto stops = p::focus_stops(sc.page, true, ReplayMode::Games, sc.clips);
    for (int s : stops) CHECK(count(rects, s) > 0);
    for (const p::CtlRect& c : rects) {
      seen.insert(c.ref.ctl);
      const bool click_only = c.ref.ctl == p::kCtlReplayRemove || c.ref.ctl == p::kCtlCellDelete ||
                              c.ref.ctl == p::kCtlShotCellDelete || c.ref.ctl == p::kCtlBarStrip || c.ref.ctl == p::kCtlClose;
      CHECK_EQ(has(stops, c.ref.ctl), !click_only);
      const auto on = p::page_of(c.ref.ctl);
      CHECK(!on || *on == sc.page || (sc.clips.open && *on == p::Page::Clips));
    }
    if (!sc.clips.open || sc.page == p::Page::Clips) CHECK(std::is_sorted(stops.begin(), stops.end()));
    CHECK(stops[0] == p::kCtlPage && stops[1] == p::kCtlTheme);
  }
  for (int c = 0; c <= p::kCtlClose; ++c) CHECK(seen.count(c) == 1);  // every control is on a screen
}

TEST(panel_clip_stops) {
  using V = std::vector<int>;
  CHECK(p::focus_stops(p::Page::Clips, false, ReplayMode::Games, kGrid) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipGroup, p::kCtlClipGrid, p::kCtlOpenFolder}));
  CHECK(p::focus_stops(p::Page::Clips, false, ReplayMode::Games, {false, 0, 1, 0, 0}) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipGroup, p::kCtlOpenFolder}));  // no clips
  CHECK(p::focus_stops(p::Page::Clips, false, ReplayMode::Games, {true, 2, 0, 0, 2}) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlRecent, p::kCtlAllClips, p::kCtlClipCopy, p::kCtlClipFolder, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger,
           p::kCtlPlay, p::kCtlSeek, p::kCtlTrack0, p::kCtlTrack0 + 1}));  // one that cannot be edited
  CHECK(p::focus_stops(p::Page::Clips, false, ReplayMode::Games, {true, 2, 0, 0, 1, true, false}) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlRecent, p::kCtlAllClips, p::kCtlClipCopy, p::kCtlClipFolder, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger,
           p::kCtlPlay, p::kCtlTrimFrom, p::kCtlSeek, p::kCtlTrimTo, p::kCtlTrack0, p::kCtlCrop, p::kCtlSaveAs, p::kCtlSaveBytes,
           p::kCtlSaveClip, p::kCtlSaveUndo}));
  const Screen open{p::Page::Clips, {true, 0, 0, 0, 0, true, false, 0.25f, 0.75f}};
  const auto tools = p::control_rects(lay(open), 0, ReplayMode::Games, -1, open.clips);
  CHECK(count(tools, p::kCtlCropBox) == 0 && count(tools, p::kCtlCrop) == 6 && count(tools, p::kCtlSaveAs) == 3);
  const RectI from = p::trim_handle(lay(open), 0.25f, false), bar = lay(open).seek;
  CHECK(p::hit_control(tools, from.l, bar.t + 3).ctl == p::kCtlTrimFrom && p::hit_control(tools, from.r + 2, bar.t + 3).ctl == p::kCtlSeek);
  CHECK(!has(p::focus_stops(p::Page::Capture, false, ReplayMode::Games, {}), p::kCtlRecent));  // none yet
  CHECK(has(p::focus_stops(p::Page::Capture, false, ReplayMode::Games, {}), p::kCtlAllClips));
  const auto capture = p::focus_stops(p::Page::ReplayKeys, false, ReplayMode::Games, kBeside);
  CHECK(capture[2] == p::kCtlLastClip && capture[3] == p::kCtlSaveReplay && capture[4] == p::kCtlRecord);
  const Screen two{p::Page::Clips, {false, 0, 2, 3, 0}};
  CHECK_EQ(count(p::control_rects(lay(two), 0, ReplayMode::Games, -1, two.clips), p::kCtlClipGrid), 3);
  const auto grid = p::control_rects(lay(two), 0, ReplayMode::Games, -1, two.clips);
  CHECK_EQ(count(grid, p::kCtlCellDelete), 3);
  const RectI del = p::cell_delete(lay(two).cell[2]);
  CHECK(p::hit_control(grid, del.l + 1, del.t + 1) == (p::CtlRef{p::kCtlCellDelete, 2}));
  CHECK(p::hit_control(grid, del.l - 1, del.t + 1) == (p::CtlRef{p::kCtlClipGrid, 2}));
  CHECK(p::cell_of({p::kCtlCellDelete, 2}) == 2 && p::cell_of({p::kCtlClipGrid, 1}) == 1 && p::cell_of({p::kCtlRecent, 1}) == -1);
  CHECK_EQ(count(p::control_rects(lay(two), 0, ReplayMode::Games, -1, two.clips), p::kCtlClipGroup), 2);
}

TEST(panel_last_clip_stops) {
  using V = std::vector<int>;
  const auto first = [](const p::ClipsShown& c, size_t n) {
    const V v = p::focus_stops(p::Page::Capture, false, ReplayMode::Games, c);
    return V(v.begin(), v.begin() + std::min(n, v.size()));
  };
  // Its controls come right after the themes, then the settings under it.
  CHECK(first(kLast, 17) == (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger, p::kCtlCropBox, p::kCtlPlay, p::kCtlTrimFrom,
                               p::kCtlSeek, p::kCtlTrimTo, p::kCtlSaveBytes, p::kCtlLastCrop, p::kCtlLastSize, p::kCtlLastSound, p::kCtlSaveClip,
                               p::kCtlSaveUndo, p::kCtlRes}));
  CHECK(first({.open = true, .edits = true}, 13) ==  // no sound, no box, not CUSTOM
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger, p::kCtlPlay, p::kCtlTrimFrom, p::kCtlSeek, p::kCtlTrimTo, p::kCtlLastCrop,
           p::kCtlLastSize, p::kCtlSaveClip, p::kCtlSaveUndo}));
  CHECK(first({.open = true}, 8) ==  // not read yet
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger, p::kCtlPlay, p::kCtlSeek, p::kCtlRes}));
  const Screen plain{p::Page::Capture, {.open = true, .edits = true}};
  const auto rects = p::control_rects(lay(plain), 0, ReplayMode::Games, -1, plain.clips);
  CHECK(count(rects, p::kCtlSaveBytes) == 0 && count(rects, p::kCtlLastSound) == 0 && count(rects, p::kCtlLastCrop) == 3);
}

TEST(panel_large_clip_stops) {
  using V = std::vector<int>;
  for (p::Page page : {p::Page::Clips, p::Page::Capture, p::Page::ReplayKeys}) {  // the same wherever it was opened
    CHECK(p::focus_stops(page, true, ReplayMode::Games, kLarge) ==
          (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipCopy, p::kCtlClipFolder, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger, p::kCtlCropBox,
             p::kCtlPlay, p::kCtlTrimFrom, p::kCtlSeek, p::kCtlTrimTo, p::kCtlSaveClip, p::kCtlSaveUndo}));
    CHECK(p::focus_stops(page, true, ReplayMode::Games, {.open = true, .recent = 4, .large = true}) ==  // not read yet
          (V{p::kCtlPage, p::kCtlTheme, p::kCtlClipCopy, p::kCtlClipFolder, p::kCtlClipDelete, p::kCtlClipClose, p::kCtlClipLarger, p::kCtlPlay,
             p::kCtlSeek}));
  }
}

TEST(panel_shot_stops) {
  using V = std::vector<int>;
  CHECK(p::focus_stops(p::Page::Shots, false, ReplayMode::Games, {.recent = 4, .shots = 1}) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlShotGroup, p::kCtlShotGrid, p::kCtlKeepCopied, p::kCtlShotsFolder}));
  CHECK(p::focus_stops(p::Page::Shots, false, ReplayMode::Games, {.recent = 4}) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlShotGroup, p::kCtlKeepCopied, p::kCtlShotsFolder}));  // none
  CHECK(p::focus_stops(p::Page::Shots, false, ReplayMode::Games, {.recent = 4, .shots = 1, .shot = true}) ==
        (V{p::kCtlPage, p::kCtlTheme, p::kCtlShotCopy, p::kCtlShotFolder, p::kCtlShotDelete, p::kCtlShotClose}));
  const Screen two{p::Page::Shots, {.shots = 2}};
  const auto grid = p::control_rects(lay(two), 0, ReplayMode::Games, -1, two.clips);
  CHECK(count(grid, p::kCtlShotGrid) == 2 && count(grid, p::kCtlShotCellDelete) == 2 && count(grid, p::kCtlShotGroup) == 3);
  CHECK(count(grid, p::kCtlClipGrid) == 0 && count(grid, p::kCtlClipGroup) == 0 && count(grid, p::kCtlOpenFolder) == 0);
  const RectI del = p::cell_delete(lay(two).cell[1]);
  CHECK(p::hit_control(grid, del.l + 1, del.t + 1) == (p::CtlRef{p::kCtlShotCellDelete, 1}));
}

TEST(panel_page_of) {
  CHECK(p::page_of(p::kCtlShotGroup) == p::Page::Shots && p::page_of(p::kCtlShotLast) == p::Page::Shots);
  CHECK(!p::page_of(p::kCtlRecent) && !p::page_of(p::kCtlAllClips));
  CHECK(p::page_of(p::kCtlClipGroup) == p::Page::Clips && p::page_of(p::kCtlClipLast) == p::Page::Clips);
  CHECK(!p::page_of(p::kCtlPage) && !p::page_of(p::kCtlTheme) && !p::page_of(p::kCtlClose));
  CHECK(p::page_of(p::kCtlRes) == p::Page::Capture);
  CHECK(p::page_of(p::kCtlSoundLast) == p::Page::Capture);
  CHECK(p::page_of(p::kCtlReplay) == p::Page::ReplayKeys);
  CHECK(p::page_of(p::kCtlKey0 + 8) == p::Page::ReplayKeys);
}

TEST(panel_desktop_mode_drops_the_games_list) {
  const p::Layout l = lay(p::Page::ReplayKeys);
  const auto desk = p::control_rects(l, p::kReplayRows, ReplayMode::Desktop);
  const auto stops = p::focus_stops(p::Page::ReplayKeys, true, ReplayMode::Desktop);
  for (int c : {int(p::kCtlReplayRefresh), int(p::kCtlReplayAdd), int(p::kCtlReplayList), int(p::kCtlReplayRemove)}) {
    CHECK_EQ(count(desk, c), 0);
    CHECK(!has(stops, c));
  }
  CHECK_EQ(count(desk, p::kCtlReplayMode), 3);
  CHECK(p::control_rects(l, 2, ReplayMode::Auto).size() == p::control_rects(l, 2, ReplayMode::Games).size());
  CHECK(!has(p::focus_stops(p::Page::ReplayKeys, false, ReplayMode::Games), p::kCtlReplayList));  // an empty list
}

TEST(panel_sessions_follow_the_games) {
  const p::Layout l = lay(p::Page::ReplayKeys);
  const auto stops = p::focus_stops(p::Page::ReplayKeys, true, ReplayMode::Games);
  const auto add = std::find(stops.begin(), stops.end(), p::kCtlReplayAdd);
  CHECK(stops.end() - add > 3 && add[1] == p::kCtlSessions && add[2] == p::kCtlSessionsGb && add[3] == p::kCtlKey0);
  for (const auto& [mode, on] : {std::pair{ReplayMode::Desktop, true}, {ReplayMode::Games, false}, {ReplayMode::Auto, false}, {ReplayMode::Auto, true}}) {
    const bool usable = on && mode == ReplayMode::Auto;
    const auto rects = p::control_rects(l, 3, mode, -1, {}, on);
    const auto s = p::focus_stops(p::Page::ReplayKeys, true, mode, {}, on);
    for (int c : {int(p::kCtlSessions), int(p::kCtlSessionsGb)}) {
      CHECK_EQ(count(rects, c), int(usable));
      CHECK_EQ(has(s, c), usable);
    }
  }
}

TEST(panel_hits_say_which_part) {
  const p::Layout l = lay(p::Page::Capture);
  const auto rects = p::control_rects(l, 0, ReplayMode::Games);
  auto at = [&](RectI r) { return p::hit_control(rects, (r.l + r.r) / 2, (r.t + r.b) / 2); };
  CHECK(at(l.res.prev) == (p::CtlRef{p::kCtlRes, p::kStepPrev}));
  CHECK(at(l.res.name) == (p::CtlRef{p::kCtlRes, p::kStepName}));
  CHECK(at(l.res.next) == (p::CtlRef{p::kCtlRes, p::kStepNext}));
  // The theme picker: one button while closed; open, the same button in the same place and the six other themes.
  CHECK(at(l.theme_shown) == (p::CtlRef{p::kCtlTheme, p::kThemeToggle}));
  CHECK(at(l.theme[0]).ctl != p::kCtlTheme);
  p::Layout moved = l;
  p::make_room_for_themes(moved);
  for (int chosen = 0; chosen < kThemeCount; ++chosen) {
    const auto open = p::control_rects(moved, 0, ReplayMode::Games, chosen);
    for (int i = 0; i < 4; ++i)
      CHECK(p::hit_control(open, moved.pages[size_t(i)].r - 2, 30) == (p::CtlRef{p::kCtlPage, i}));
    CHECK_EQ(count(open, p::kCtlTheme), kThemeCount);
    CHECK(p::hit_control(open, l.theme_button.l, l.theme_button.t) == (p::CtlRef{p::kCtlTheme, p::kThemeToggle}));
    CHECK(p::hit_control(open, l.theme_shown.l + 3, l.theme_shown.t + 3) == (p::CtlRef{p::kCtlTheme, p::kThemeToggle}));
    std::set<int> places;
    for (RectI r : l.theme) places.insert(p::hit_control(open, r.l + 3, r.t + 3).sub);
    CHECK(places.size() == size_t(kThemeCount - 1) && places.count(chosen) == 0 && places.count(p::kThemeToggle) == 0);
  }
  CHECK(at(l.pages[1]) == (p::CtlRef{p::kCtlPage, 1}));
  CHECK(at(l.fps[2]) == (p::CtlRef{p::kCtlFps, 2}));
  CHECK(at(l.close).ctl == p::kCtlClose);
  CHECK_EQ(at(l.stage).ctl, -1);
  const p::Layout r = lay(p::Page::ReplayKeys);
  const auto rr = p::control_rects(r, 3, ReplayMode::Games);
  const RectI x = r.replay_rows[2].remove, n = r.replay_rows[2].name, gone = r.replay_rows[1].name;
  CHECK(p::hit_control(rr, x.l + 1, x.t + 1) == (p::CtlRef{p::kCtlReplayRemove, 2}));
  CHECK(p::hit_control(rr, n.l + 1, n.t + 1) == (p::CtlRef{p::kCtlReplayList, 2}));
  CHECK_EQ(p::hit_control(p::control_rects(r, 1, ReplayMode::Games), gone.l + 1, gone.t + 1).ctl, -1);
}

TEST(panel_page_is_remembered) {
  const auto tmp = javil_test::tmp_path(L"panel_page.ini");
  DeleteFileW(tmp.c_str());
  CHECK(p::load_page(tmp) == p::Page::Capture);  // no file
  Settings s = default_settings();
  s.fps = 30;
  CHECK(save_settings(tmp, s));
  CHECK(p::save_page(tmp, p::Page::ReplayKeys));
  CHECK(p::load_page(tmp) == p::Page::ReplayKeys);
  CHECK_EQ(load_settings(tmp).fps, 30);
  CHECK(save_settings(tmp, s));  // a settings save keeps the page
  CHECK(p::load_page(tmp) == p::Page::ReplayKeys);
  CHECK(p::save_page(tmp, p::Page::Clips) && p::load_page(tmp) == p::Page::Clips);
  CHECK(p::save_page(tmp, p::Page::Shots) && p::load_page(tmp) == p::Page::Shots);
  WritePrivateProfileStringW(L"settings_ui", L"page", L"banana", tmp.c_str());
  CHECK(p::load_page(tmp) == p::Page::Capture);
  CHECK(p::save_page(tmp, p::Page::Capture) && p::load_page(tmp) == p::Page::Capture);
  DeleteFileW(tmp.c_str());
}

TEST(panel_header_line_is_remembered) {
  const auto tmp = javil_test::tmp_path(L"panel_line.ini");
  DeleteFileW(tmp.c_str());
  CHECK_EQ(p::load_header_line(tmp), -1);  // no file
  CHECK(!p::save_header_line(tmp, 7));
  CHECK(GetFileAttributesW(tmp.c_str()) == INVALID_FILE_ATTRIBUTES);  // the tray tells a first run by its absence
  Settings s = default_settings();
  CHECK(save_settings(tmp, s));
  CHECK_EQ(p::load_header_line(tmp), -1);
  CHECK(p::save_header_line(tmp, 7) && p::save_page(tmp, p::Page::ReplayKeys));
  CHECK(save_settings(tmp, s));  // a settings save keeps it
  CHECK_EQ(p::load_header_line(tmp), 7);
  WritePrivateProfileStringW(L"settings_ui", L"line", L"banana", tmp.c_str());
  CHECK_EQ(p::load_header_line(tmp), -1);
  DeleteFileW(tmp.c_str());
}

TEST(panel_symbol_is_remembered) {
  const auto tmp = javil_test::tmp_path(L"panel_cross.ini");
  DeleteFileW(tmp.c_str());
  CHECK_EQ(p::load_symbol(tmp), -1);
  CHECK(!p::save_symbol(tmp, 7));
  CHECK(GetFileAttributesW(tmp.c_str()) == INVALID_FILE_ATTRIBUTES);  // never makes the file
  Settings s = default_settings();
  CHECK(save_settings(tmp, s) && p::save_header_line(tmp, 3) && p::save_symbol(tmp, 17));
  CHECK(save_settings(tmp, s));  // a settings save keeps it
  CHECK_EQ(p::load_symbol(tmp), 17);
  CHECK_EQ(p::load_header_line(tmp), 3);
  WritePrivateProfileStringW(L"settings_ui", L"cross", L"18", tmp.c_str());
  CHECK_EQ(p::load_symbol(tmp), -1);
  DeleteFileW(tmp.c_str());
}

TEST(panel_intro_is_remembered) {
  const auto tmp = javil_test::tmp_path(L"panel_intro.ini");
  DeleteFileW(tmp.c_str());
  CHECK_EQ(p::load_intro(tmp), -1);
  CHECK(!p::save_intro(tmp, IntroScene::Light));
  CHECK(GetFileAttributesW(tmp.c_str()) == INVALID_FILE_ATTRIBUTES);  // never makes the file
  Settings s = default_settings();
  CHECK(save_settings(tmp, s) && p::save_header_line(tmp, 3) && p::save_intro(tmp, IntroScene::Spoken));
  CHECK(save_settings(tmp, s));  // a settings save keeps it
  CHECK_EQ(p::load_intro(tmp), int(IntroScene::Spoken));
  CHECK_EQ(p::load_header_line(tmp), 3);
  WritePrivateProfileStringW(L"settings_ui", L"intro", L"dust", tmp.c_str());
  CHECK_EQ(p::load_intro(tmp), -1);
  DeleteFileW(tmp.c_str());
}

TEST(panel_steppers_wrap_and_start_at_an_end) {
  CHECK_EQ(p::step_to(0, 4, 1), 1);
  CHECK_EQ(p::step_to(3, 4, 1), 0);
  CHECK_EQ(p::step_to(0, 4, -1), 3);
  CHECK_EQ(p::step_to(-1, 4, 1), 0);  // the saved choice is not in the list: unplugged
  CHECK_EQ(p::step_to(-1, 4, -1), 3);
  CHECK_EQ(p::step_to(0, 1, -1), 0);
}

TEST(panel_scale_fits_a_narrow_screen) {
  CHECK(p::fit_scale(1.0f, 1920) == 1.0f);
  CHECK(p::fit_scale(1.25f, 1366) == 1.25f);
  const float s = p::fit_scale(2.0f, 1366);  // 1608 px would not fit
  CHECK(s < 2.0f && s * p::kW <= 1366.0f && s * p::kW > 1365.0f);
  CHECK(p::fit_scale(1.0f, 0) == 1.0f);  // no work area to go by
}

TEST(esc_step_order) {
  CHECK(p::esc_step(true, true) == p::EscStep::Themes);
  CHECK(p::esc_step(true, false) == p::EscStep::Themes);
  CHECK(p::esc_step(false, true) == p::EscStep::Clip);
  CHECK(p::esc_step(false, false) == p::EscStep::Window);
  CHECK(p::esc_step(false, true, true) == p::EscStep::Smaller);  // then the clip, then Settings
  CHECK(p::esc_step(true, true, true) == p::EscStep::Themes);
}
