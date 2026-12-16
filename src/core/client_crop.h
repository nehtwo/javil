#pragma once
#include "core/resolution.h"

namespace javil {

// Window capture: a frame covers the window's DWM extended frame bounds (`frame`, screen px) and `content` of it is
// valid. The window's client area (`client`, screen px) is what the program draws; the caption and the resize border
// around it are left out. Returns the box to copy, in frame px (top-left of the frame is 0,0): the client minus the
// frame's top-left, clamped to `content`. When the client is empty or does not overlap the frame (a minimised window,
// a window that is going away), the whole content: {0, 0, content.w, content.h}.
RectI client_crop(RectI frame, RectI client, Size content);

// Where a crop box from client_crop is on the screen.
RectI client_screen_rect(RectI frame, RectI crop);

}  // namespace javil
