#pragma once
// The process that saves an edited clip (--export), so that Settings can close and a fault in it costs nothing else.
#include <string>

#include "core/clip_edit.h"

namespace javil {

// Saves beside the clip as `<name> edit.mp4`, tells the tray and returns 0. `quiet` (for tests): nobody is told and
// nothing is logged. `line`: the result in words, `saved=<path> bytes=<n> ...` or `failed ...`.
// 3: failed, 4: cancelled, 6: another one is running.
int run_export(const ExportRequest& r, bool quiet, std::wstring& line);

}  // namespace javil
