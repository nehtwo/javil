#pragma once
// Pure decisions behind the settings window: rebind outcomes and the text shown on its controls.
#include <windows.h>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/game_detect.h"
#include "core/hotkey.h"
#include "core/settings.h"

namespace javil {

// The message under the key boxes: at most this long (REPLAY + KEYS breaks it over two lines).
inline constexpr size_t kKeyMessageChars = 55;

struct RebindVerdict {
  bool save = false;     // store the proposed hotkey
  std::wstring message;  // shown in the key message slot; empty clears it
};

// A KeyBox proposed `h` for `self` (an empty `h` is Backspace: clear). A binding another action already has is
// refused without asking the tray. Otherwise `ask_tray` runs once: nullopt means javil isn't running (save anyway,
// it applies on the next start); else the kTryHotkey* reply, with 0 for a failed or timed-out send.
RebindVerdict decide_rebind(const std::array<Hotkey, kHotkeyActionCount>& keys, HotkeyAction self, Hotkey h,
                            const std::function<std::optional<LRESULT>()>& ask_tray);

// Capture actions (bit = HotkeyAction index) bound in `keys` that the tray does not hold, from its
// WM_JAVIL_QUERY_HELD reply: another app had the key when the tray registered it. 0 without kQueryHeldValid. SAVE REPLAY is only counted when `replay_on`: the tray does not hold it otherwise.
uint32_t keys_not_held(const std::array<Hotkey, kHotkeyActionCount>& keys, LRESULT reply, bool replay_on);
// The message for those keys (fits kKeyMessageChars); empty for 0.
std::wstring keys_in_use_message(uint32_t not_held);

// The frame-rate radios: the offered choices, plus the saved value if it isn't among them (sorted), so a 120 fps
// setting on a 60 Hz setup still shows as selected and is never rewritten.
std::vector<int> fps_radio_values(const std::vector<int>& choices, int saved);

// `s` if it fits in max_chars, else "..." and the tail, starting at a backslash when the tail holds one.
std::wstring elide_left(const std::wstring& s, size_t max_chars);

// The app picker button's text for one entry (without brackets): RECORDED WINDOW'S APP for kRecordedWindowApp (or
// an empty name), else the exe, cut with "..." to fit.
std::wstring app_choice_label(const std::wstring& entry, size_t max_chars);
inline constexpr wchar_t kNoPrograms[] = L"NO PROGRAMS";
// The button's text for the chosen entries: NO PROGRAMS, the one entry, or "FIRST + N MORE" with the first cut so
// the whole fits max_chars (at least 21, the shortest text for the recorded window).
std::wstring app_choices_label(const std::vector<std::wstring>& entries, size_t max_chars);

inline constexpr size_t kMicDeviceChars = 38, kCameraDeviceChars = 29;  // what fits in the device buttons
// A device name in capitals; one too long is cut with "..." at the end (spaces before the dots dropped).
std::wstring device_label(const std::wstring& name, size_t max_chars);

inline constexpr wchar_t kRecordedWindowsApp[] = L"RECORDED WINDOW'S APP";
inline constexpr wchar_t kNoAppsNote[] = L"NO APPS PLAYING SOUND RIGHT NOW.";

inline constexpr wchar_t kMaxAppsNote[] = L"UP TO 8 PROGRAMS.";
inline constexpr wchar_t kAppsHintNote[] = L"TICK UP TO 8 PROGRAMS.";
// The picker's last line, always there so the rows never move: the refusal, else the idle note, else the hint.
const wchar_t* app_picker_note(bool any_playing, bool refused);

// The picker's entries, fixed while it is open: kRecordedWindowApp first, then the ticked programs (playing or not)
// sorted, then the other playing programs. `playing` is sorted and lower-case; `ticked` is Settings::app_exes.
std::vector<std::wstring> app_picker_entries(const std::vector<std::wstring>& playing,
                                             const std::vector<std::wstring>& ticked);
// One row, "[x] NAME" or "[ ] NAME", for each entry.
std::vector<std::wstring> app_picker_rows(const std::vector<std::wstring>& entries,
                                          const std::vector<std::wstring>& ticked);
// `entry` ticked or unticked. A 9th tick (kMaxAppExes) is refused: `refused`, the list unchanged. The result is
// ordered like app_exes: kRecordedWindowApp first, then sorted.
struct AppToggle {
  std::vector<std::wstring> ticked;
  bool refused = false;
};
AppToggle app_picker_toggle(const std::vector<std::wstring>& ticked, const std::wstring& entry);
// The picker closed with `ticked`: stores it as app_exes. With none left, APPLICATION SOUND turns off. True when
// anything changed.
bool apply_app_choice(Settings& s, const std::vector<std::wstring>& ticked);

// Full image paths to unique, sorted, lower-case file names, without javil.exe and empty entries.
std::vector<std::wstring> normalize_exe_names(const std::vector<std::wstring>& paths);

// Resolution radios in display order: ORIGINAL 2160 1440 1080 720 480.
inline constexpr int kResolutionCount = 6;
ResolutionCap resolution_at(int i);
int resolution_index(ResolutionCap cap);
std::wstring resolution_text(ResolutionCap cap);  // "1080P", or "ORIGINAL"

// The BITRATE slider's info line, e.g. "25 MBPS . ABOUT 190 MB A MINUTE . GOOD FOR MOST GAMES" (a middle dot).
// Video only. At most kBitrateInfoChars characters, the width of one 12 px line.
// mbps * 60 / 8 and the sound tracks after the first, to the nearest 5 below 100 and the nearest 10 from 100 up.
int bitrate_mb_per_minute(int mbps, int tracks = 1);
const wchar_t* bitrate_band(int mbps);

inline constexpr int kEncoderCount = 2;

// One line of the INSTANT REPLAY game list.
struct ReplayGameRow {
  std::wstring path;  // full exe path, as stored
  std::wstring name;
  GameSource source = GameSource::Added;  // Added when the user added it, else the launcher found it in
  bool added = false;                     // in replay_games
  bool detected = false;                  // seen and recognised from a library folder
  bool operator==(const ReplayGameRow&) const = default;
};
// The list, sorted by name (then path): every added path, and every seen path the library folders in `rules`
// recognise that `excluded` doesn't drop. A path both added and detected is one row (source Added). `rules.added`
// and `rules.excluded` are ignored; the lists passed in are used.
std::vector<ReplayGameRow> replay_game_rows(const GameRules& rules, const std::vector<std::wstring>& seen,
                                            const std::vector<std::wstring>& added,
                                            const std::vector<std::wstring>& excluded);
// [ X ]: an added row leaves replay_games, a detected row goes to replay_excluded (both for a row that is both).
void remove_replay_game(Settings& s, const ReplayGameRow& row);
// [ ADD GAME ]: adds the path to replay_games and takes it off replay_excluded.
void add_replay_game(Settings& s, const std::wstring& path);

// The list's selected row and first visible row, kept in range for `count` rows with `rows` visible at a time.
struct ReplayListPos {
  int sel = 0, top = 0;
};
ReplayListPos replay_list_select(ReplayListPos p, int count, int rows, int delta);  // moves the selection, scrolls to it
ReplayListPos replay_list_scroll(ReplayListPos p, int count, int rows, int delta);  // scrolls; the selection stays visible

// After the list was rebuilt from `old_rows` to `new_rows`: the selection follows its game by path (when the game is
// gone, the same row number, kept in range) and the first visible row follows its game too, so rows added or dropped
// above the window do not move what the user is looking at.
ReplayListPos replay_list_after_rebuild(const std::vector<ReplayGameRow>& old_rows,
                                        const std::vector<ReplayGameRow>& new_rows, ReplayListPos old, int rows);

// Where the slider starts when CUSTOM is picked: the current length (1-60; out of range gives 10).
int replay_custom_start(int minutes);

// The level beside the microphone meter: OFF with the microphone unticked, -- until TEST or LISTEN runs, then dBFS from
// the meter's position (0..1 is -60..0).
std::wstring mic_level_text(bool mic_on, bool running, float level);
// How many of the replay strip's 6 rows a minute fills at this bitrate, 1..6.
int replay_dot_rows(int mbps);
// The strip's cells, w x h: a column a minute for an hour and six rows. The last `minutes` columns have 5 x 5 dots in
// their lowest `rows`; every other place has a single cell. Needs w >= 480 and h >= 31.
std::vector<uint8_t> replay_dots(int w, int h, int minutes, int rows);
// A key with its modifiers as one letter each: "A+S+F10".
std::wstring replay_key_short(const Hotkey& h);
// A key's full name, or the short one when that is over max_chars (cut if even that is too long).
std::wstring key_text(const Hotkey& h, size_t max_chars);

}  // namespace javil
