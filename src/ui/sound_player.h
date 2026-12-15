#pragma once
// Plays the synthesised action sounds (core/sounds.h) with PlaySoundW. winmm.dll is delay-loaded: only these calls
// load it, so the tray never does.
#include "core/sounds.h"

namespace javil {

// Plays `sound` at `volume` (0-100) and returns when it has ended. Volume 0 plays nothing.
void play_sound_sync(Sound sound, int volume);

// Starts `sound` and returns at once; a newer call stops the one still playing. Call from one thread only (the UI's).
// Volume 0 plays nothing but still stops the one playing; nothing in winmm is called until a sound has been started.
void play_sound_async(Sound sound, int volume);

}  // namespace javil
