#pragma once
// Deleting a clip to the Recycle Bin, and only there.
#include <windows.h>

#include <string>

namespace javil {

// NoBin: Windows could only delete it for good (a network or USB drive), so nothing was deleted.
enum class Deleted { Yes, NoBin, Failed };
Deleted recycle_clip(const std::wstring& path, HWND owner);  // a thread with COM, single-threaded

}  // namespace javil
