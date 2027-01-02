#pragma once
// The Settings window's controls: their focus order, click targets, and the page each is on. No Win32 windows here, so
// tests can pin it.
#include <optional>
#include <string>
#include <vector>

#include "core/intro_logic.h"
#include "core/panel_layout.h"

namespace javil::panel {

// Focus (Tab) order: each column top to bottom, left to right. A group of segments, a stepper and the game list are one
// stop each.
enum Ctl : int {
  kCtlPage,   // CAPTURE / REPLAY + KEYS / CLIPS / SCREENSHOTS
  kCtlTheme,  // the swatches (sub = place in theme_in_order, or kThemeToggle)

  // On the picture
  kCtlLastClip,
  kCtlSaveReplay,
  kCtlRecord,  // or STOP

  kCtlRes,  // stepper
  kCtlFps,
  kCtlBitrate,
  kCtlDrawing,
  kCtlEncoder,
  kCtlMic,
  kCtlMicTest,
  kCtlMicDevice,  // stepper
  kCtlNoise,
  kCtlListen,
  kCtlAppSound,
  kCtlPicker,
  kCtlSysSound,
  kCtlSeparateTracks,
  kCtlCamera,
  kCtlCameraTest,
  kCtlCameraDevice,  // stepper
  kCtlCameraRes,     // stepper
  kCtlCameraAspect,
  kCtlCameraSize,
  kCtlCameraPos,  // stepper
  kCtlCameraOnScreen,
  kCtlChange,
  kCtlAutostart,
  kCtlSkipIntro,
  kCtlSound0,  // + slider index: RECORD START, RECORD STOP, REPLAY SAVED, SCREENSHOT, GIF
  kCtlSoundLast = kCtlSound0 + kSoundSliderCount - 1,

  kCtlReplay,
  kCtlReplayMinutes,  // 5 / 10 / 20 / CUSTOM
  kCtlReplaySlider,   // 1 to 60 minutes
  kCtlReplayMode,     // GAMES / DESKTOP / AUTO
  kCtlReplayMic,
  kCtlReplayCamera,
  kCtlReplayList,    // Up and Down pick a row (sub = visible row)
  kCtlReplayRemove,  // a row's X (sub = visible row); takes clicks only
  kCtlReplayRefresh,
  kCtlReplayAdd,
  kCtlSessions,    // RECORD WHOLE SESSION
  kCtlSessionsGb,  // 10 to 500 GB
  kCtlKey0,  // + HotkeyAction index
  kCtlKeyLast = kCtlKey0 + kHotkeyActionCount - 1,

  // On every page but the grids (sub = visible row)
  kCtlRecent,
  kCtlAllClips,

  kCtlClipGroup,  // the games (sub = visible row)
  kCtlClipGrid,   // sub = visible cell
  kCtlCellDelete,  // DELETE on a clip there (sub = visible cell); takes clicks only
  kCtlOpenFolder,
  kCtlClipCopy,  // from here on: a clip is open
  kCtlClipFolder,
  kCtlClipDelete,
  kCtlClipClose,
  kCtlClipLarger,  // the icon on its picture: larger, or smaller again
  kCtlCropBox,  // the picture, while there is a box on it
  kCtlPlay,
  kCtlTrimFrom,
  kCtlSeek,
  kCtlBarStrip,  // under it, while it shows a part of a long clip; takes clicks only
  kCtlTrimTo,
  kCtlTrack0,  // + row
  kCtlTrackLast = kCtlTrack0 + kTrackRows - 1,
  kCtlCrop,       // sub = CropShape
  kCtlSaveAs,     // sub = SaveSize
  kCtlSaveBytes,  // CUSTOM's slider
  kCtlLastCrop,   // steppers and a list in the crops', the sizes' and the tracks' place where the last clip is open
  kCtlLastSize,
  kCtlLastSound,
  kCtlSaveClip,
  kCtlSaveUndo,  // UNDO ALL CHANGES, or CANCEL
  kCtlClipLast = kCtlSaveUndo,

  kCtlShotGroup,       // sub = ShotGroup
  kCtlShotGrid,        // sub = visible cell
  kCtlShotCellDelete,  // takes clicks only
  kCtlKeepCopied,
  kCtlShotsFolder,
  kCtlShotCopy,  // from here on: one is open
  kCtlShotFolder,
  kCtlShotDelete,
  kCtlShotClose,
  kCtlShotLast = kCtlShotClose,

  kCtlClose,  // takes clicks only
};

// CtlRef::sub on a stepper: its name opens the list, its arrows step.
enum StepPart : int { kStepName = 0, kStepPrev = 1, kStepNext = 2 };
// CtlRef::sub on the theme picker's button, which opens and closes it.
inline constexpr int kThemeToggle = kThemeCount;

// A control, and the part of it: a segment, a stepper's part or a list row.
struct CtlRef {
  int ctl = -1;
  int sub = 0;
  bool operator==(const CtlRef&) const = default;
};
struct CtlRect {
  CtlRef ref;
  RectI rect;
};

// The page a control is on; nothing for the ones on several. Most of CLIPS' are also where the last clip is open.
std::optional<Page> page_of(int ctl);

// What of the clips and the screenshots is on screen: one of them open, and how many rows, cells and tracks are filled.
struct ClipsShown {
  bool open = false;
  int recent = 0, groups = 0, cells = 0, tracks = 0;
  bool edits = false, crop = false;  // it can be edited; a box is on its picture
  float from = 0, to = 1;            // what the trim keeps, of what the bar shows
  int shots = 0;                     // cells filled on SCREENSHOTS
  bool shot = false;                 // one of them is open
  bool custom = false;               // its size is CUSTOM
  bool large = false;                // the clip fills the window, which fills the monitor
  bool strip = false;                // the bar shows a part of it
};

// Every click target of the layout's page; the first match wins. `replay_rows`: game rows visible (0..kReplayRows).
// DESKTOP leaves the game list, its buttons and SESSIONS without targets, and without `replay_on` SESSIONS has none. `chosen_theme`: its place in
// theme_in_order while the theme picker is open, or -1: closed, only its button is a target.
std::vector<CtlRect> control_rects(const Layout& l, int replay_rows, ReplayMode mode, int chosen_theme = -1,
                                   const ClipsShown& clips = {}, bool replay_on = true);
// Which of Layout::theme holds the theme at `place` while `chosen` (another one) has the button.
int theme_slot(int place, int chosen);
// The target under a design point, or {}.
CtlRef hit_control(const std::vector<CtlRect>& rects, int x, int y);
// The grid's cell a target is on, or -1.
int cell_of(CtlRef t);
// What Esc closes, with no list open.
enum class EscStep { Themes, Smaller, Clip, Window };
EscStep esc_step(bool themes_open, bool clip_open, bool large = false);  // clip_open: or a screenshot

// The page's focus stops in Tab order; the last clip's come right after the themes. A list is one only when it has rows.
std::vector<int> focus_stops(Page page, bool replay_has_rows, ReplayMode mode, const ClipsShown& clips = {}, bool replay_on = true);

// The row a stepper's arrow moves to (delta 1 or -1), wrapping. `current` -1, a choice that is no longer in the list:
// the first or the last.
int step_to(int current, int count, int delta);

// The page Settings opens on: [settings_ui] page = capture | replay | clips | screenshots. Anything else is CAPTURE.
Page load_page(const std::wstring& ini_path);
bool save_page(const std::wstring& ini_path, Page page);

// The header_line() Settings last showed: [settings_ui] line. -1 when there is none.
// Saving never makes the file: its absence is how the tray knows a first run.
int load_header_line(const std::wstring& ini_path);
bool save_header_line(const std::wstring& ini_path, int line);
// The same for the last symbol (core/symbols.h): [settings_ui] cross.
int load_symbol(const std::wstring& ini_path);
bool save_symbol(const std::wstring& ini_path, int symbol);
// And for the last of the intro's six pictures (core/intro_logic.h): [settings_ui] intro, by its name.
int load_intro(const std::wstring& ini_path);
bool save_intro(const std::wstring& ini_path, IntroScene scene);

}  // namespace javil::panel
