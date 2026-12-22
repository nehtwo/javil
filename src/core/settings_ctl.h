#pragma once
// The Settings window's control stops and which card each belongs to, with the pure rules for what a folded card
// leaves reachable: tab stops and click targets. No Win32 here, so tests can pin it.
#include <cstdint>
#include <vector>

#include "core/card_fold.h"
#include "core/settings_layout.h"

namespace javil {

// Focus (Tab) order. Each radio group is one stop; the close button takes clicks only.
enum SettingsCtl : int {
  kCtlFoldRecording,  // a card's legend: the fold toggle, first in its card's tab order
  kCtlRes,
  kCtlFps,
  kCtlBitrate,
  kCtlDrawing,
  kCtlFoldAudio,
  kCtlMic,
  kCtlMicTest,
  kCtlMicDevice,
  kCtlNoise,
  kCtlListen,
  kCtlAppSound,
  kCtlPicker,
  kCtlSysSound,
  kCtlSeparateTracks,
  kCtlFoldCamera,
  kCtlCamera,
  kCtlCameraDevice,
  kCtlCameraRes,
  kCtlCameraTest,
  kCtlCameraAspect,
  kCtlCameraSize,
  kCtlCameraPos,
  kCtlCameraOnScreen,
  kCtlFoldReplay,
  kCtlReplay,         // INSTANT REPLAY checkbox
  kCtlReplayMinutes,  // the 5 / 10 / 20 / CUSTOM radios
  kCtlReplayMinus,    // the CUSTOM stepper, shown only for CUSTOM
  kCtlReplayPlus,
  kCtlReplayMic,
  kCtlReplayCamera,
  kCtlReplayMode,     // the GAMES / DESKTOP / AUTO radios (sub 0 / 1 / 2)
  kCtlReplayRefresh,
  kCtlReplayAdd,
  kCtlReplayList,    // the game list: one stop, Up/Down pick a row
  kCtlReplayRemove,  // a row's [ X ] (sub = visible row); takes clicks only, never focus
  kCtlFoldKeybinds,
  kCtlKey0,  // + HotkeyAction index
  kCtlFoldGeneral = kCtlKey0 + kHotkeyActionCount,
  kCtlTheme,
  kCtlChange,
  kCtlAutostart,
  kCtlSkipIntro,
  kCtlFoldSounds,
  kCtlSound0,  // + slider index: RECORD START, RECORD STOP, REPLAY SAVED, SCREENSHOT, GIF
  kCtlSoundLast = kCtlSound0 + kSoundSliderCount - 1,
  kCtlAdvanced,  // until pressed; then kCtlEncoder takes its place
  kCtlEncoder,
  kCtlClose,
};

// A control, and the radio within its group.
struct CtlRef {
  int ctl = -1;
  int sub = 0;
  bool operator==(const CtlRef&) const = default;
};

// The legend stop of each card, in card order. The enum keeps them in that order, which ctl_card relies on.
int fold_ctl(int card);
// The card of a legend stop, else -1.
int fold_card(int ctl);
// The card a control stop belongs to (SettingsCardId): its legend stop and every stop up to the next card's legend.
// -1 for the rows under the cards and the close button. A control added anywhere between two legends joins that card.
int ctl_card(int ctl);

// A click target in design px.
struct CtlRect {
  CtlRef ref;
  RectI rect;
};
// Every click target of the layout, first match wins: each card's legend bar, then the controls of the open cards
// (a folded card has none), then the game list's rows. `replay_custom`: the CUSTOM stepper is shown;
// `replay_rows`: game rows visible (0..kReplayListRows), each with its [ X ]; `advanced`: the encoder button stands
// in for [ ADVANCED ]; `replay_mode`: DESKTOP leaves REFRESH, ADD GAME and the list without targets (GAMES and AUTO
// keep them).
std::vector<CtlRect> control_rects(const SettingsLayout& l, bool replay_custom, int replay_rows, bool advanced,
                                   ReplayMode replay_mode);
// The target under a design point, or {}.
CtlRef hit_control(const std::vector<CtlRect>& rects, int x, int y);

// Focus stops in Tab order: each card's legend, then its controls unless it is folded (the stepper only for CUSTOM,
// the game list only when it has rows; a row's [ X ] never), ending with [ ADVANCED ] or, once `advanced`, the
// encoder drop-down. With `replay_mode` DESKTOP, REFRESH, ADD GAME and the list are no stops either (GAMES and AUTO
// keep them).
std::vector<int> settings_focus_stops(uint32_t open_cards, bool replay_custom, bool replay_has_rows, bool advanced,
                                      ReplayMode replay_mode);

}  // namespace javil
