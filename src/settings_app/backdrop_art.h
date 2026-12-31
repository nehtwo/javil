#pragma once
// The pictures behind the Settings window and the intro, from the exe's resources.
#include "core/backdrop.h"

namespace javil {

// Null when the resource does not parse. Read once.
const ToneMap* backdrop_art();
const ToneMap* dust_art();  // the intro's rare one

}  // namespace javil
