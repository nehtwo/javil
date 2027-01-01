#pragma once
// What the tray is doing, as Settings asks for it once a second (WM_JAVIL_QUERY_STATE), and how Settings shows it.
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/settings.h"

namespace javil {

struct CaptureState {
  bool known = false;  // the tray answered
  bool busy = false;   // something is being picked, recorded or finished, or waits for the replay to let go
  bool recording = false;
  bool replay_on = false, replay_running = false, replay_blocked = false;
  bool saving = false;  // a replay
  int seconds = 0;      // recorded so far
  bool operator==(const CaptureState&) const = default;
};
LRESULT pack_state(const CaptureState& s);
CaptureState unpack_state(LRESULT reply);

// The line over the picture, in parts: what instant replay does, how much it keeps, and the drive's room.
std::vector<std::wstring> capture_line(const CaptureState& s, ReplayMode mode, int minutes, std::optional<uint64_t> free_bytes);

enum class RecordButton { Off, Record, Stop };
RecordButton record_button(const CaptureState& s);
bool can_save_replay(const CaptureState& s);

}  // namespace javil
