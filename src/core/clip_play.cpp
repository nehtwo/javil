#include "core/clip_play.h"

#include <algorithm>

namespace javil {

void TrackMixer::mix(const std::vector<const float*>& tracks, const std::vector<bool>& on, size_t frames, float* out) {
  const size_t n = tracks.size();
  auto ticked = [&](size_t i) { return i < on.size() && on[i]; };
  std::vector<float> target(n, 0.0f);
  if (n > 2) {
    bool all = true;
    for (size_t i = 1; i < n; ++i) all = all && ticked(i);
    for (size_t i = 1; i < n; ++i) target[i] = !all && ticked(i) ? 1.0f : 0.0f;
    target[0] = all ? 1.0f : 0.0f;
  } else if (n > 0) {
    target[0] = ticked(0) ? 1.0f : 0.0f;
  }
  if (gain.size() != n) gain = target;
  std::fill(out, out + frames * 2, 0.0f);
  for (size_t t = 0; t < n; ++t) {
    float g = gain[t];
    if (g == 0.0f && target[t] == 0.0f) continue;
    // Counted in whole steps, so it ends exactly on its target.
    int left = int((target[t] > g ? target[t] - g : g - target[t]) * kTickRamp + 0.5f);
    const float way = target[t] > g ? 1.0f : -1.0f;
    for (size_t i = 0; i < frames; ++i) {
      if (left > 0) g = target[t] - way * float(--left) / kTickRamp;
      out[i * 2] += tracks[t][i * 2] * g;
      out[i * 2 + 1] += tracks[t][i * 2 + 1] * g;
    }
    gain[t] = g;
  }
  for (size_t i = 0; i < frames * 2; ++i) out[i] = std::clamp(out[i], -1.0f, 1.0f);
}

FrameStep frame_step(int64_t frame_ms, int64_t clock_ms, int64_t frame_len_ms) {
  if (clock_ms < frame_ms) return FrameStep::Wait;
  return clock_ms - frame_ms <= frame_len_ms ? FrameStep::Show : FrameStep::Drop;
}

}  // namespace javil
