#pragma once
#include <windows.h>

#include <cstdint>

// Messages between the tray process and its children (javil.exe --record / --settings).
namespace javil {

inline constexpr wchar_t kTrayClass[] = L"javil.tray";  // message-only window
inline constexpr wchar_t kRecorderClass[] = L"javil.recorder";
inline constexpr wchar_t kSettingsClass[] = L"javil.settings";
inline constexpr wchar_t kMutexName[] = L"Local\\javil.single-instance";

inline constexpr UINT WM_JAVIL_STOP = WM_APP + 1;           // tray -> recorder
inline constexpr UINT WM_JAVIL_RELOAD = WM_APP + 2;         // settings -> tray
inline constexpr UINT WM_JAVIL_OPEN_SETTINGS = WM_APP + 3;  // second instance -> tray

// WM_COPYDATA dwData values (child -> tray).
inline constexpr ULONG_PTR kCopyRecorderHello = 1;     // payload: the recorder's HWND as uint64_t
inline constexpr ULONG_PTR kCopyRecordingStarted = 2;  // no payload
inline constexpr ULONG_PTR kCopyResult = 3;            // payload: RecordResultMsg
inline constexpr ULONG_PTR kCopyTryHotkey = 4;         // payload: TryHotkeyMsg; reply is a TryHotkeyReply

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

enum TryHotkeyReply : LRESULT { kHotkeyOk = 0, kHotkeyInUse = 1, kHotkeyNotAllowed = 2 };

}  // namespace javil
