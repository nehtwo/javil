#include "core/client_crop.h"

#include <algorithm>

namespace javil {

RectI client_crop(RectI frame, RectI client, Size content) {
  const RectI whole{0, 0, std::max(content.w, 0), std::max(content.h, 0)};
  if (client.w() <= 0 || client.h() <= 0) return whole;
  RectI c{client.l - frame.l, client.t - frame.t, client.r - frame.l, client.b - frame.t};
  c.l = std::max(c.l, 0);
  c.t = std::max(c.t, 0);
  c.r = std::min(c.r, whole.r);
  c.b = std::min(c.b, whole.b);
  if (c.w() <= 0 || c.h() <= 0) return whole;
  return c;
}

RectI client_screen_rect(RectI frame, RectI crop) {
  return {frame.l + crop.l, frame.t + crop.t, frame.l + crop.r, frame.t + crop.b};
}

}  // namespace javil
