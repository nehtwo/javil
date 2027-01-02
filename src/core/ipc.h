#pragma once
#include <windows.h>

#include <cstdint>

// Messages between the tray process and its children (javil.exe --record / --settings / --replay).
namespace javil {

inline constexpr wchar_t kTrayClass[] = L"javil.tray";  // message-only window
inline constexpr wchar_t kRecorderClass[] = L"javil.recorder";
inline constexpr wchar_t kSettingsClass[] = L"javil.settings";
inline constexpr wchar_t kShotClass[] = L"javil.shot";    // the screenshot editor (--shot)
inline constexpr wchar_t kGifClass[] = L"javil.gif";      // the GIF recorder and editor (--gif)
inline constexpr wchar_t kIntroClass[] = L"javil.intro";  // the start-up intro, before Settings opens
inline constexpr wchar_t kReplayClass[] = L"javil.replay";  // the instant replay process (--replay)
inline constexpr wchar_t kMutexName[] = L"Local\\javil.single-instance";
// Held by a replay process (--replay, --replay-test) for its whole run: one buffer user at a time.
inline constexpr wchar_t kReplayMutexName[] = L"Local\\javil.replay";
// Created by the recorder process (--record) for as long as it lives. The screenshot and GIF process look for it before a
// sound and stay silent while it exists, so their sounds can never reach a recording's audio.
inline constexpr wchar_t kRecorderMutexName[] = L"Local\\javil.recorder";

// Held by the process that saves an edited clip (--export): one at a time.
inline constexpr wchar_t kExportMutexName[] = L"Local\\javil.exporting";
// Its ExportState, for as long as it runs or Settings looks at it.
inline constexpr wchar_t kExportStateName[] = L"Local\\javil.export-state";

inline constexpr UINT WM_JAVIL_STOP = WM_APP + 1;           // tray -> recorder; a second --gif -> the GIF window
inline constexpr UINT WM_JAVIL_RELOAD = WM_APP + 2;         // settings -> tray
inline constexpr UINT WM_JAVIL_OPEN_SETTINGS = WM_APP + 3;  // second instance -> tray
// settings -> tray (SendMessageTimeout): the reply has bit i set for each HotkeyAction i but Stop and Draw
// whose hotkey the tray holds, and kQueryHeldValid always, so a failed send (0) never reads as "holds nothing".
inline constexpr UINT WM_JAVIL_QUERY_HELD = WM_APP + 4;
inline constexpr UINT WM_JAVIL_DRAW = WM_APP + 5;  // tray -> recorder: toggle drawing on the screen
inline constexpr UINT WM_JAVIL_SAVE_REPLAY = WM_APP + 6;  // tray -> replay: save the last minutes (ignored if saving)
inline constexpr UINT WM_JAVIL_REPLAY_TARGET = WM_APP + 7;  // tray -> AUTO replay: wParam = the front game's pid, or 0
// settings -> tray (SendMessageTimeout): the process id of the game instant replay follows, or 0.
inline constexpr UINT WM_JAVIL_QUERY_GAME = WM_APP + 8;
// settings -> tray (SendMessageTimeout): what it is doing, as pack_state (core/capture_state.h) makes it.
inline constexpr UINT WM_JAVIL_QUERY_STATE = WM_APP + 9;
inline constexpr UINT WM_JAVIL_MARK = WM_APP + 10;  // tray -> recorder or replay: mark this moment
inline constexpr LRESULT kQueryHeldValid = LRESULT(0x80000000u);

// WM_COPYDATA dwData values (child -> tray).
inline constexpr ULONG_PTR kCopyRecorderHello = 1;     // payload: the recorder's HWND as uint64_t
inline constexpr ULONG_PTR kCopyRecordingStarted = 2;  // no payload
inline constexpr ULONG_PTR kCopyResult = 3;            // payload: RecordResultMsg
inline constexpr ULONG_PTR kCopyTryHotkey = 4;         // payload: TryHotkeyMsg; reply is a kTryHotkey* value
inline constexpr ULONG_PTR kCopyReplayHello = 5;       // payload: the replay process's HWND as uint64_t
// payload: RecordResultMsg. ok=0 on a failed save, with DiskFull in warnings when the drives lacked room
// (NOT ENOUGH DISK SPACE), NothingBuffered when nothing was buffered yet (NO REPLAY RUNNING), else WriteFailed or
// SaveFailed; RecorderFailed is set either way.
inline constexpr ULONG_PTR kCopyReplaySaved = 6;
inline constexpr ULONG_PTR kCopyReplayState = 7;  // payload: ReplayStateMsg

// payload: RecordResultMsg. ok=0: `warnings` is an ExportFailure (core/clip_edit.h) and `path` is empty.
inline constexpr ULONG_PTR kCopyExported = 8;

// settings -> tray. payload: a kCommand* as uint32_t. What the record and replay buttons ask for.
inline constexpr ULONG_PTR kCopyCommand = 9;
inline constexpr uint32_t kCommandRecord = 1;      // the region picker, as its key opens it
inline constexpr uint32_t kCommandStop = 2;
inline constexpr uint32_t kCommandSaveReplay = 3;

// Shared with Settings: how far the saving is. Settings writes `cancel` only.
inline constexpr size_t kExportPath = 1024;
struct ExportState {
  LONG phase;     // ExportPhase
  LONG permille;  // 0 to 1000; starts again when the file came out too big
  LONG cancel;
  LONG failure;  // ExportFailure
  wchar_t clip[kExportPath];  // the original
  wchar_t made[kExportPath];  // once Done
};
enum ExportPhase : LONG { kExportStarting = 0, kExportRunning, kExportDone, kExportFailed, kExportCancelled };

struct RecordResultMsg {
  uint32_t ok;
  uint32_t warnings;  // Warning bits (core/format.h)
  int64_t duration_ms;
  uint64_t bytes;
  int32_t out_w, out_h, fps;
  wchar_t path[MAX_PATH];
  bool operator==(const RecordResultMsg&) const = default;
};

// What the replay process is doing. Running once capture and encoding started; the others are sent just before it
// exits without a buffer.
inline constexpr uint32_t kReplayRunning = 1;
inline constexpr uint32_t kReplayNoGpu = 2;        // no hardware encoder accepted any step-down choice
inline constexpr uint32_t kReplayDiskFull = 3;     // too little free space to start, or the disk filled up
inline constexpr uint32_t kReplayCantCapture = 4;  // no frame within 5 s, or the game's window was lost for good
inline constexpr uint32_t kReplayFailed = 5;       // any other failure (encoder, ring or capture)
// After a Stop: capture and encoding have stopped (a recording can start now); a running save still finishes and
// sends kCopyReplaySaved before the process exits.
inline constexpr uint32_t kReplayReleased = 6;
// Desktop replay only, sent just before it exits: the main monitor changed (another one became main, or it was lost
// or resized and none came back). Not a failure: the tray just starts a new replay.
inline constexpr uint32_t kReplayMonitorChanged = 7;
// AUTO replay only, informational (never ends the child): which phase it films now.
inline constexpr uint32_t kReplayAutoGame = 8;
inline constexpr uint32_t kReplayAutoDesktop = 9;
// The replay has stopped and let go of everything: another one can start. This process only finishes its session's file
// now and then exits; it must not be ended. After a failure's own state.
inline constexpr uint32_t kReplayFinishing = 10;
inline constexpr uint32_t kReplaySessionOn = 11;  // informational: the game's whole session is being recorded, or no longer
inline constexpr uint32_t kReplaySessionOff = 12;
struct ReplayStateMsg {
  uint32_t state;
};
// payload: SessionStoppedMsg. A session ended before its game did; replay goes on, and there is none until the game closed.
inline constexpr ULONG_PTR kCopySessionStopped = 10;
struct SessionStoppedMsg {
  uint32_t reason;  // replay::SessionEnd: 1 the space for sessions is used up, 2 the drive is nearly full, 3 a failed write
  uint32_t pid;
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
