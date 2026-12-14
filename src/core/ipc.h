#pragma once
#include <windows.h>

#include <cstdint>

// Messages between the tray process and its children (javil.exe --record / --settings).
namespace javil {

inline constexpr wchar_t kTrayClass[] = L"javil.tray";  // message-only window
inline constexpr wchar_t kRecorderClass[] = L"javil.recorder";
inline constexpr wchar_t kSettingsClass[] = L"javil.settings";
inline constexpr wchar_t kShotClass[] = L"javil.shot";    // the screenshot editor (--shot)
inline constexpr wchar_t kGifClass[] = L"javil.gif";      // the GIF recorder and editor (--gif)
inline constexpr wchar_t kIntroClass[] = L"javil.intro";  // the start-up intro, before Settings opens
inline constexpr wchar_t kMutexName[] = L"Local\\javil.single-instance";

inline constexpr UINT WM_JAVIL_STOP = WM_APP + 1;           // tray -> recorder; a second --gif -> the GIF window
inline constexpr UINT WM_JAVIL_RELOAD = WM_APP + 2;         // settings -> tray
inline constexpr UINT WM_JAVIL_OPEN_SETTINGS = WM_APP + 3;  // second instance -> tray
// settings -> tray (SendMessageTimeout): the reply has bit i set for each capture action and the SAVE REPLAY key (HotkeyAction index 0-6)
// whose hotkey the tray holds, and kQueryHeldValid always, so a failed send (0) never reads as "holds nothing".
inline constexpr UINT WM_JAVIL_QUERY_HELD = WM_APP + 4;
inline constexpr UINT WM_JAVIL_DRAW = WM_APP + 5;  // tray -> recorder: toggle drawing on the screen
inline constexpr LRESULT kQueryHeldValid = LRESULT(0x80000000u);

// WM_COPYDATA dwData values (child -> tray).
inline constexpr ULONG_PTR kCopyRecorderHello = 1;     // payload: the recorder's HWND as uint64_t
inline constexpr ULONG_PTR kCopyRecordingStarted = 2;  // no payload
inline constexpr ULONG_PTR kCopyResult = 3;            // payload: RecordResultMsg
inline constexpr ULONG_PTR kCopyTryHotkey = 4;         // payload: TryHotkeyMsg; reply is a kTryHotkey* value

struct RecordResultMsg {
  uint32_t ok;
  uint32_t warnings;  // Warning bits (core/format.h)
  int64_t duration_ms;
  uint64_t bytes;
  int32_t out_w, out_h, fps;
  wchar_t path[MAX_PATH];
  bool operator==(const RecordResultMsg&) const = default;
};

struct TryHotkeyMsg {
  uint32_t action;  // HotkeyAction
  uint32_t mods;    // MOD_* bits
  uint32_t vk;
};

// kCopyTryHotkey replies. 0 is never valid, so a dead tray or a failed SendMessage reads as a failure.
inline constexpr LRESULT kTryHotkeyOk = 1;          // free (registered and released), or already javil's own
inline constexpr LRESULT kTryHotkeyInUse = 2;       // held by another app
inline constexpr LRESULT kTryHotkeyNotAllowed = 3;  // hotkey_is_allowed is false, or a malformed request

}  // namespace javil
