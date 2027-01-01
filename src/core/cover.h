#pragma once
// Whether anything of a window can be seen.
#include <vector>

#include "core/resolution.h"

namespace javil {

// Every pixel of r lies under one of `above`.
bool fully_covered(RectI r, const std::vector<RectI>& above);

}  // namespace javil
