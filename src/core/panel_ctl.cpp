#include "core/panel_ctl.h"

#include <windows.h>

#include <algorithm>

#include "core/gabriel.h"
#include "core/symbols.h"
#include "core/widgets_logic.h"

namespace javil::panel {
namespace {
constexpr wchar_t kSection[] = L"settings_ui", kPageKey[] = L"page", kLineKey[] = L"line", kCrossKey[] = L"cross",
                  kIntroKey[] = L"intro",
                  kCapture[] = L"capture", kReplay[] = L"replay", kClips[] = L"clips", kShots[] = L"screenshots";
}

std::optional<Page> page_of(int ctl) {
  if (ctl >= kCtlRes && ctl <= kCtlSoundLast) return Page::Capture;
  if (ctl >= kCtlReplay && ctl <= kCtlKeyLast) return Page::ReplayKeys;
  if (ctl >= kCtlClipGroup && ctl <= kCtlClipLast) return Page::Clips;
  if (ctl >= kCtlShotGroup && ctl <= kCtlShotLast) return Page::Shots;
  return std::nullopt;
}

int theme_slot(int place, int chosen) { return place < chosen ? place : place - 1; }

std::vector<CtlRect> control_rects(const Layout& l, int replay_rows, ReplayMode mode, int chosen_theme,
                                   const ClipsShown& clips, bool replay_on) {
  std::vector<CtlRect> v;
  auto one = [&](int ctl, RectI r, int sub = 0) {
    if (r.w() > 0 && r.h() > 0) v.push_back({{ctl, sub}, r});  // the other page's rects are empty
  };
  auto many = [&](int ctl, const auto& rects) {
    for (size_t i = 0; i < rects.size(); ++i) one(ctl, rects[i], int(i));
  };
  auto step = [&](int ctl, const StepperRects& s) {
    one(ctl, s.prev, kStepPrev);
    one(ctl, s.name, kStepName);
    one(ctl, s.next, kStepNext);
  };
  one(kCtlClose, l.close);
  many(kCtlPage, l.pages);
  one(kCtlTheme, l.theme_button, kThemeToggle);
  for (int i = 0; i < kThemeCount && chosen_theme >= 0; ++i)
    if (i != chosen_theme) one(kCtlTheme, l.theme[size_t(theme_slot(i, chosen_theme))], i);

  one(kCtlLastClip, l.last_clip);
  one(kCtlSaveReplay, l.save_replay);
  one(kCtlRecord, l.record);

  step(kCtlRes, l.res);
  many(kCtlFps, l.fps);
  one(kCtlBitrate, l.bitrate);
  one(kCtlDrawing, l.drawing);
  many(kCtlEncoder, l.encoder);
  one(kCtlMic, l.mic);
  one(kCtlMicTest, l.mic_test);
  step(kCtlMicDevice, l.mic_device);
  one(kCtlNoise, l.noise);
  one(kCtlListen, l.listen);
  one(kCtlAppSound, l.app_sound);
  one(kCtlPicker, l.picker);
  one(kCtlSysSound, l.sys_sound);
  one(kCtlSeparateTracks, l.separate);
  one(kCtlCamera, l.camera);
  one(kCtlCameraTest, l.camera_test);
  step(kCtlCameraDevice, l.camera_device);
  step(kCtlCameraRes, l.camera_res);
  many(kCtlCameraAspect, l.camera_aspect);
  many(kCtlCameraSize, l.camera_size);
  step(kCtlCameraPos, l.camera_pos);
  one(kCtlCameraOnScreen, l.camera_on_screen);
  one(kCtlChange, l.change);
  one(kCtlAutostart, l.autostart);
  one(kCtlSkipIntro, l.skip_intro);
  for (int i = 0; i < kSoundSliderCount; ++i) one(kCtlSound0 + i, l.sound[size_t(i)]);

  one(kCtlReplay, l.replay);
  many(kCtlReplayMinutes, l.replay_minutes);
  one(kCtlReplaySlider, l.replay_slider);
  many(kCtlReplayMode, l.replay_mode);
  one(kCtlReplayMic, l.replay_mic);
  one(kCtlReplayCamera, l.replay_camera);
  if (replay_follows_games(mode)) {
    const int rows = std::clamp(replay_rows, 0, kReplayRows);
    for (int i = 0; i < rows; ++i) one(kCtlReplayRemove, l.replay_rows[size_t(i)].remove, i);
    for (int i = 0; i < rows; ++i) one(kCtlReplayList, l.replay_rows[size_t(i)].row, i);
    one(kCtlReplayRefresh, l.replay_refresh);
    one(kCtlReplayAdd, l.replay_add);
    if (replay_on) {
      one(kCtlSessions, l.sessions);
      one(kCtlSessionsGb, l.sessions_slider);
    }
  }
  for (int i = 0; i < kHotkeyActionCount; ++i) one(kCtlKey0 + i, l.key_box[size_t(i)]);

  for (int i = 0; i < std::min(clips.recent, kRecentClips); ++i) one(kCtlRecent, l.recent[size_t(i)].all, i);
  one(kCtlAllClips, l.all_clips);
  if (l.keep_copied.w() > 0) {  // SCREENSHOTS' grid
    for (int i = 0; i < 3; ++i) one(kCtlShotGroup, l.group[size_t(i)], i);
    for (int i = 0; i < std::min(clips.shots, kGridCells); ++i) {
      one(kCtlShotCellDelete, cell_delete(l.cell[size_t(i)]), i);
      one(kCtlShotGrid, l.cell[size_t(i)].all, i);
    }
    one(kCtlKeepCopied, l.keep_copied);
    one(kCtlShotsFolder, l.open_folder);
    return v;
  }
  one(kCtlShotCopy, l.shot_copy);
  one(kCtlShotFolder, l.shot_folder);
  one(kCtlShotDelete, l.shot_delete);
  one(kCtlShotClose, l.shot_close);
  for (int i = 0; i < std::min(clips.groups, kGroupRows); ++i) one(kCtlClipGroup, l.group[size_t(i)], i);
  for (int i = 0; i < std::min(clips.cells, kGridCells); ++i) {
    one(kCtlCellDelete, l.cell[size_t(i)].all.w() > 0 ? cell_delete(l.cell[size_t(i)]) : RectI{}, i);
    one(kCtlClipGrid, l.cell[size_t(i)].all, i);
  }
  one(kCtlOpenFolder, l.open_folder);
  one(kCtlClipCopy, l.clip_copy);
  one(kCtlClipFolder, l.clip_folder);
  one(kCtlClipDelete, l.clip_delete);
  one(kCtlClipClose, l.clip_close);
  one(kCtlClipLarger, l.clip_larger);
  one(kCtlPlay, l.play);
  if (clips.edits && l.seek.w() > 0) {
    one(kCtlTrimFrom, trim_handle(l, clips.from, false));
    one(kCtlTrimTo, trim_handle(l, clips.to, true));
    if (clips.crop) one(kCtlCropBox, l.video);
    many(kCtlCrop, l.crop);
    many(kCtlSaveAs, l.save_as);
    if (l.last_sound.w() == 0 || clips.custom) one(kCtlSaveBytes, l.size_slider);
    step(kCtlLastCrop, l.last_crop);
    step(kCtlLastSize, l.last_size);
    if (clips.tracks > 0) one(kCtlLastSound, l.last_sound);
    one(kCtlSaveClip, l.save_clip);
    one(kCtlSaveUndo, l.save_undo);
  }
  if (clips.strip) one(kCtlBarStrip, {l.seek.l, l.seek.b - 2, l.seek.r, l.seek.b + 6});
  one(kCtlSeek, l.seek);
  for (int i = 0; i < std::min(clips.tracks, kTrackRows); ++i) one(kCtlTrack0 + i, l.track[size_t(i)]);
  return v;
}

CtlRef hit_control(const std::vector<CtlRect>& rects, int x, int y) {
  for (const CtlRect& c : rects)
    if (x >= c.rect.l && x < c.rect.r && y >= c.rect.t && y < c.rect.b) return c.ref;
  return {};
}

int cell_of(CtlRef t) { return t.ctl == kCtlClipGrid || t.ctl == kCtlCellDelete ? t.sub : -1; }

EscStep esc_step(bool themes_open, bool clip_open, bool large) {
  return themes_open ? EscStep::Themes : large ? EscStep::Smaller : clip_open ? EscStep::Clip : EscStep::Window;
}

std::vector<int> focus_stops(Page page, bool replay_has_rows, ReplayMode mode, const ClipsShown& clips, bool replay_on) {
  const bool games = replay_follows_games(mode), grid = page == Page::Shots || (page == Page::Clips && !clips.open);
  const bool controls = page == Page::Capture || page == Page::ReplayKeys;
  const bool last = controls && clips.open;
  std::vector<int> v;
  if (clips.open && clips.large) {
    v = {kCtlPage, kCtlTheme, kCtlClipCopy, kCtlClipFolder, kCtlClipDelete, kCtlClipClose, kCtlClipLarger};
    if (clips.edits && clips.crop) v.push_back(kCtlCropBox);
    v.push_back(kCtlPlay);
    if (clips.edits) v.push_back(kCtlTrimFrom);
    v.push_back(kCtlSeek);
    if (clips.edits) v.insert(v.end(), {kCtlTrimTo, kCtlSaveClip, kCtlSaveUndo});
    return v;
  }
  for (int c = 0; c < kCtlClose; ++c) {
    if (const auto on = page_of(c); on && *on != page && !(last && *on == Page::Clips)) continue;
    if (c == kCtlReplayRemove || c == kCtlCellDelete || c == kCtlBarStrip || (c == kCtlReplayList && !(games && replay_has_rows))) continue;
    if ((!controls || last) && c >= kCtlLastClip && c <= kCtlRecord) continue;
    if (last ? c == kCtlClipCopy || c == kCtlClipFolder || (c >= kCtlTrack0 && c <= kCtlSaveAs) || (c == kCtlSaveBytes && !clips.custom) ||
                   (c == kCtlLastSound && clips.tracks == 0)
             : c >= kCtlLastCrop && c <= kCtlLastSound)
      continue;
    if ((grid || clips.recent == 0) && c == kCtlRecent) continue;
    if (grid && (c == kCtlAllClips || (c >= kCtlClipCopy && c <= kCtlClipLast))) continue;
    if (!grid && c >= kCtlClipGroup && c <= kCtlOpenFolder) continue;
    if (c == kCtlClipGrid && clips.cells == 0) continue;
    if (c == kCtlShotCellDelete || (c == kCtlShotGrid && clips.shots == 0)) continue;
    if (c >= kCtlShotGroup && c <= kCtlShotLast && (c >= kCtlShotCopy) != clips.shot) continue;
    if (c >= kCtlTrack0 && c <= kCtlTrackLast && c - kCtlTrack0 >= clips.tracks) continue;
    if (!clips.edits && (c == kCtlTrimFrom || c == kCtlTrimTo || (c >= kCtlCrop && c <= kCtlClipLast))) continue;
    if (c == kCtlCropBox && !(clips.edits && clips.crop)) continue;
    if (!games && (c == kCtlReplayRefresh || c == kCtlReplayAdd)) continue;
    if (!(games && replay_on) && (c == kCtlSessions || c == kCtlSessionsGb)) continue;
    v.push_back(c);
  }
  if (last) std::stable_partition(v.begin(), v.end(), [](int c) { return c <= kCtlTheme || (c >= kCtlClipCopy && c <= kCtlClipLast); });
  return v;
}

int step_to(int current, int count, int delta) {
  if (current < 0) return delta > 0 ? 0 : std::max(0, count - 1);
  return radio_move(current, count, delta);
}

Page load_page(const std::wstring& ini_path) {
  wchar_t buf[32];
  GetPrivateProfileStringW(kSection, kPageKey, kCapture, buf, 32, ini_path.c_str());
  auto is = [&](const wchar_t* name) { return CompareStringOrdinal(buf, -1, name, -1, TRUE) == CSTR_EQUAL; };
  return is(kReplay) ? Page::ReplayKeys : is(kClips) ? Page::Clips : is(kShots) ? Page::Shots : Page::Capture;
}

bool save_page(const std::wstring& ini_path, Page page) {
  const wchar_t* name = page == Page::ReplayKeys ? kReplay : page == Page::Clips ? kClips : page == Page::Shots ? kShots : kCapture;
  return ensure_settings_file(ini_path) && WritePrivateProfileStringW(kSection, kPageKey, name, ini_path.c_str());
}

namespace {
std::wstring ui_value(const std::wstring& ini_path, const wchar_t* key) {
  wchar_t buf[16];
  GetPrivateProfileStringW(kSection, key, L"", buf, 16, ini_path.c_str());
  return buf;
}

bool save_ui_value(const std::wstring& ini_path, const wchar_t* key, int value) {
  return GetFileAttributesW(ini_path.c_str()) != INVALID_FILE_ATTRIBUTES &&
         WritePrivateProfileStringW(kSection, key, std::to_wstring(value).c_str(), ini_path.c_str());
}
}  // namespace

int load_header_line(const std::wstring& ini_path) { return parse_header_line(ui_value(ini_path, kLineKey)); }
bool save_header_line(const std::wstring& ini_path, int line) { return save_ui_value(ini_path, kLineKey, line); }
int load_symbol(const std::wstring& ini_path) { return parse_symbol(ui_value(ini_path, kCrossKey)); }
bool save_symbol(const std::wstring& ini_path, int symbol) { return save_ui_value(ini_path, kCrossKey, symbol); }

int load_intro(const std::wstring& ini_path) {
  const auto s = parse_intro_scene(ui_value(ini_path, kIntroKey));
  return s && *s != IntroScene::Dust ? int(*s) : -1;
}
bool save_intro(const std::wstring& ini_path, IntroScene scene) {
  return GetFileAttributesW(ini_path.c_str()) != INVALID_FILE_ATTRIBUTES &&
         WritePrivateProfileStringW(kSection, kIntroKey, std::wstring(intro_scene_name(scene)).c_str(), ini_path.c_str());
}

}  // namespace javil::panel
