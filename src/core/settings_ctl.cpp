#include "core/settings_ctl.h"

#include <algorithm>

namespace javil {
namespace {

constexpr int kFold[kCardCount] = {kCtlFoldRecording, kCtlFoldAudio,    kCtlFoldCamera,  kCtlFoldReplay,
                                   kCtlFoldKeybinds,  kCtlFoldGeneral, kCtlFoldSounds};
// ctl_card reads a card as the stops from its legend up to the next legend, so the legends must run in card order.
static_assert(kCtlFoldRecording < kCtlFoldAudio && kCtlFoldAudio < kCtlFoldCamera && kCtlFoldCamera < kCtlFoldReplay &&
              kCtlFoldReplay < kCtlFoldKeybinds && kCtlFoldKeybinds < kCtlFoldGeneral &&
              kCtlFoldGeneral < kCtlFoldSounds && kCtlFoldSounds < kCtlSoundLast);
static_assert(kCtlFoldRecording == 0 && kCtlSoundLast < kCtlAdvanced);

}  // namespace

int fold_ctl(int card) { return kFold[std::clamp(card, 0, kCardCount - 1)]; }

int fold_card(int ctl) {
  for (int c = 0; c < kCardCount; ++c)
    if (kFold[c] == ctl) return c;
  return -1;
}

int ctl_card(int ctl) {
  if (ctl < kFold[0] || ctl > kCtlSoundLast) return -1;
  int card = 0;
  while (card + 1 < kCardCount && ctl >= kFold[card + 1]) ++card;
  return card;
}

std::vector<CtlRect> control_rects(const SettingsLayout& l, bool replay_custom, int replay_rows, bool advanced,
                                   ReplayMode replay_mode) {
  std::vector<CtlRect> v;
  for (int c = 0; c < kCardCount; ++c) v.push_back({{fold_ctl(c), 0}, l.cards[size_t(c)].bar});
  auto one = [&](int ctl, RectI r, int sub = 0) { v.push_back({{ctl, sub}, r}); };
  for (size_t i = 0; i < l.res.size(); ++i) one(kCtlRes, l.res[i], int(i));
  for (size_t i = 0; i < l.fps.size(); ++i) one(kCtlFps, l.fps[i], int(i));
  one(kCtlBitrate, l.bitrate);
  one(kCtlDrawing, l.drawing);
  one(kCtlMic, l.mic);
  one(kCtlMicTest, l.mic_test);
  one(kCtlMicDevice, l.mic_device);
  one(kCtlNoise, l.noise);
  one(kCtlListen, l.listen);
  one(kCtlAppSound, l.app_sound);
  one(kCtlPicker, l.picker);
  one(kCtlSysSound, l.sys_sound);
  one(kCtlSeparateTracks, l.separate);
  one(kCtlCamera, l.camera);
  one(kCtlCameraDevice, l.camera_device);
  one(kCtlCameraRes, l.camera_res);
  one(kCtlCameraTest, l.camera_test);
  for (size_t i = 0; i < 3; ++i) one(kCtlCameraAspect, l.camera_aspect[i], int(i));
  for (size_t i = 0; i < 3; ++i) one(kCtlCameraSize, l.camera_size[i], int(i));
  one(kCtlCameraPos, l.camera_pos);
  one(kCtlCameraOnScreen, l.camera_on_screen);
  one(kCtlReplay, l.replay);
  for (size_t i = 0; i < l.replay_minutes.size(); ++i) one(kCtlReplayMinutes, l.replay_minutes[i], int(i));
  if (replay_custom) {
    one(kCtlReplayMinus, l.replay_step_minus);
    one(kCtlReplayPlus, l.replay_step_plus);
  }
  one(kCtlReplayMic, l.replay_mic);
  one(kCtlReplayCamera, l.replay_camera);
  for (size_t i = 0; i < l.replay_mode.size(); ++i) one(kCtlReplayMode, l.replay_mode[i], int(i));
  const bool games_list = replay_follows_games(replay_mode);  // GAMES and AUTO; DESKTOP greys it
  if (games_list) {
    one(kCtlReplayRefresh, l.replay_refresh);
    one(kCtlReplayAdd, l.replay_add);
  }
  const int rows = games_list ? std::clamp(replay_rows, 0, kReplayListRows) : 0;
  for (int i = 0; i < rows; ++i) one(kCtlReplayRemove, l.replay_rows[size_t(i)].remove, i);
  for (int a = 0; a < kHotkeyActionCount; ++a) one(kCtlKey0 + a, l.key_box[size_t(a)]);
  for (size_t i = 0; i < l.theme.size(); ++i) one(kCtlTheme, l.theme[i], int(i));
  one(kCtlChange, l.change);
  one(kCtlAutostart, l.autostart);
  one(kCtlSkipIntro, l.skip_intro);
  for (int i = 0; i < kSoundSliderCount; ++i) one(kCtlSound0 + i, l.sound[size_t(i)]);
  for (int i = 0; i < rows; ++i)
    one(kCtlReplayList, {l.replay_list_body.l, l.replay_rows[size_t(i)].row.t, l.replay_list_body.r,
                         l.replay_rows[size_t(i)].row.b}, i);
  if (advanced) one(kCtlEncoder, l.encoder);
  else one(kCtlAdvanced, l.advanced);
  std::erase_if(v, [](const CtlRect& c) { return c.rect.w() <= 0 || c.rect.h() <= 0; });  // folded cards
  return v;
}

CtlRef hit_control(const std::vector<CtlRect>& rects, int x, int y) {
  for (const CtlRect& c : rects)
    if (x >= c.rect.l && x < c.rect.r && y >= c.rect.t && y < c.rect.b) return c.ref;
  return {};
}

std::vector<int> settings_focus_stops(uint32_t open_cards, bool replay_custom, bool replay_has_rows, bool advanced,
                                      ReplayMode replay_mode) {
  const bool games_list = replay_follows_games(replay_mode);
  std::vector<int> v;
  for (int c = kCtlFoldRecording; c <= kCtlSoundLast; ++c) {
    const int card = ctl_card(c);
    if (c != fold_ctl(card) && !(open_cards & card_bit(card))) continue;  // a folded card's controls
    if ((c == kCtlReplayMinus || c == kCtlReplayPlus) && !replay_custom) continue;
    if (c == kCtlReplayList && (!replay_has_rows || !games_list)) continue;
    if (!games_list && (c == kCtlReplayRefresh || c == kCtlReplayAdd)) continue;
    if (c == kCtlReplayRemove) continue;
    v.push_back(c);
  }
  v.push_back(advanced ? kCtlEncoder : kCtlAdvanced);
  return v;
}

}  // namespace javil
