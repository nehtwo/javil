#pragma once
// The instant replay buffer folder. File system only (no Media Foundation), so the tray can empty it too.
#include <string>

namespace javil {

// The ring's own files: header.bin, piece-<digits>.bin and the joiner's cut.mp4 (any case). Nothing else in the
// buffer folder is ever deleted.
bool is_ring_file(const std::wstring& name);
// Deletes the ring's files directly in `dir` (not in subfolders); anything else is left alone.
void empty_buffer(const std::wstring& dir);
// %LOCALAPPDATA%\javil\replay (empty if the known folder cannot be read).
std::wstring default_buffer_dir();

}  // namespace javil
