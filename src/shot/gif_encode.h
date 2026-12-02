#pragma once
// Writes an animated GIF with Windows' own encoder (WIC): each frame gets its own 256-colour palette and an
// error-diffusion dither, and the GIF loops forever.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/gif_logic.h"
#include "core/resolution.h"

namespace javil {

// `frame(i, px)` fills frame i of runs.size() (top-down BGRA, size.w x size.h); runs[i].delay_cs is how long it
// shows. `progress(done, total)`, if given, is called after each frame and may return false to cancel. False if
// anything failed or it was cancelled; a partial file is then deleted. COM must be initialised.
bool write_gif(const std::wstring& path, Size size, const std::vector<GifRun>& runs,
               const std::function<bool(int, std::vector<uint32_t>&)>& frame,
               const std::function<bool(int, int)>& progress = {});

}  // namespace javil
