#pragma once
// The pictures behind the Settings window and the intro, from the exe's resources.
#include "core/art_motion.h"
#include "core/backdrop.h"

namespace javil {

// Null when the resource does not parse. Read once.
const ToneMap* backdrop_art();
ArtMotion* backdrop_motion();  // the same picture moving; made when first asked for
const ToneMap* dust_art();  // the intro's rare one
const ToneMap* fools_art();  // colours, not tones: core/fools.h

}  // namespace javil
