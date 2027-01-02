#pragma once
// The joke behind the wordmark: nine clicks on it and, a little later, "Two Fools" (res/fools.bin, made by
// scripts/make-fools.py), laughing in the strip where the print had its caption.
#include <cstdint>
#include <vector>

#include "core/backdrop.h"
#include "core/resolution.h"

namespace javil {

inline constexpr int kFoolsClicks = 9;
inline constexpr uint64_t kFoolsPauseMs = 2000;  // a longer pause between two clicks starts the count again
inline constexpr unsigned kFoolsDelayMs = 9000;  // from the last click to the picture

class FoolsClicks {
 public:
  bool click(uint64_t now_ms);  // true: that was the last one, and the count starts again

 private:
  int n_ = 0;
  uint64_t last_ = 0;
};

// The picture in design px, and its laughing strip.
inline constexpr int kFoolsW = 708, kFoolsH = 555;
inline constexpr RectI kFoolsStrip{14, 513, 694, 541};

// Where the picture goes in a client area, and how much it is enlarged: centred, at the window's scale, or smaller when
// the window is too low for that.
struct FoolsPlace {
  RectI at;
  float scale = 1.0f;
};
FoolsPlace fools_place(int client_w, int client_h, float scale);

// Premultiplied BGRA. The picture is empty when the map is not the picture's size.
std::vector<uint32_t> fools_picture(const ToneMap& t);
std::vector<uint32_t> fools_strip(uint64_t ms);  // HAHAHA without an end, `ms` into its run to the left

}  // namespace javil
