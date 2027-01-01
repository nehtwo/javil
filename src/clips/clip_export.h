#pragma once
// Saving part of a clip as a new one: the picture is decoded, cropped, scaled and encoded again, and the ticked sound
// tracks are mixed again. The original is only read. For a process of its own, on a thread with COM.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/resolution.h"

namespace javil {

struct ClipEdit {
  int64_t from_ms = 0, to_ms = 0;  // to_ms 0: the end. It starts with the picture on screen at from_ms
  RectI crop{};                    // of the picture as shown; empty: all of it
  std::vector<bool> on;            // by sound track, the mix first
  bool separate = true;            // the ticked tracks follow the mix as tracks of their own
  Size size{};                     // of the new picture
  int fps = 0;                     // most pictures a second; 0: the clip's own
  int64_t video_bps = 0;
  int sound_bps = 192'000;  // of each track
  bool strict = false;      // hold the bitrate at every moment, for a file that must not be too big
};
struct ExportResult {
  HRESULT hr = E_FAIL;  // E_ABORT: stopped
  uint64_t bytes = 0;
  bool hardware = false;  // the graphics card did it
  HRESULT card = S_OK;    // why it did not
};
// Writes `to`, which is deleted again when it fails. The graphics card first, unless `allow_hardware` is off, then the
// processor. `progress` gets 0 to 1000, `stop` is looked at between pictures.
ExportResult export_clip(const std::wstring& from, const std::wstring& to, const ClipEdit& e, bool allow_hardware,
                         const std::function<void(int)>& progress, const std::atomic<bool>& stop);

}  // namespace javil
