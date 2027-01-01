#pragma once
#include <windows.h>

#include "core/resolution.h"

namespace javil {

// Other windows hide all of `area` (client px). See-through and oddly shaped ones do not count.
bool behind_windows(HWND hwnd, RectI area);

}  // namespace javil
