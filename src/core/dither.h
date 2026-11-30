#pragma once

namespace javil {

// 4x4 Bayer threshold in (0, 1) for pixel (x, y); tiles every 4 pixels.
float bayer_threshold(int x, int y);

// True when the pixel takes the lighter of the two dither colours at this brightness (0..1).
bool dither_is_light(int x, int y, float brightness);

// Size in pixels of one dither dot: round(3 * scale), at least 1.
int dot_size_px(float scale);

}  // namespace javil
