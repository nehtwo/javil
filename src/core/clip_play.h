#pragma once
// Playing a clip: mixing the ticked sound tracks, and which picture is due.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace javil {

inline constexpr int kTickRamp = 480;  // frames a tick takes to be fully heard: 10 ms, so it never clicks

// Interleaved stereo. tracks[0] is the mix: it is used alone while every other track is on, and when there are at most two
// tracks, where on[0] switches it. Otherwise the ticked ones are added up.
struct TrackMixer {
  std::vector<float> gain;  // where each track's stands; empty: the next block starts at once as ticked
  void mix(const std::vector<const float*>& tracks, const std::vector<bool>& on, size_t frames, float* out);
};

// Show: due, or late by no more than its own length. Drop: later than that, so the next one is due too.
enum class FrameStep { Wait, Show, Drop };
FrameStep frame_step(int64_t frame_ms, int64_t clock_ms, int64_t frame_len_ms);

}  // namespace javil
