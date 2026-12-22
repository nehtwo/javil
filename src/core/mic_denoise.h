#pragma once
// NOISE SUPPRESSION: the microphone's packets through a noise filter, placed back on the recording's timeline. Pure: no
// WASAPI and no resources, so tests can pin it.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace javil {

constexpr int kDenoiseBlock = 480;  // frames a filter takes and gives at a time: 10 ms at kMixRate

// A noise filter. False when there is none.
struct Denoiser {
  // Filters one block of kDenoiseBlock mono samples (-1..1). What comes out is what went in `delay` samples ago.
  std::function<void(float* out, const float* in)> block;
  int delay = 0;  // whole blocks
  explicit operator bool() const { return bool(block); }
};
// Takes `frames` interleaved stereo frames that belong at timeline frame `at`.
using DenoiseSink = std::function<void(int64_t at, const float* stereo, size_t frames)>;

// Cuts packets of any length into blocks for the filter and gives every block back at the position its sound was
// recorded at. The filter always gets an unbroken signal.
class DenoiseFramer {
 public:
  explicit DenoiseFramer(Denoiser filter);
  // `frames` stereo frames recorded at timeline frame `at` (null: silence). Frames before the end of the previous
  // packet are dropped. A gap is filled: up to 1 ms by holding the last sample, up to 1 s with silence; after a longer
  // one the sound so far is finished, as flush() does, and a new piece starts at `at`.
  void push(int64_t at, const float* stereo, size_t frames, const DenoiseSink& out);
  // Gives out what the filter still holds, up to the last frame pushed. The next push starts a new piece.
  void flush(const DenoiseSink& out);

 private:
  enum class Side { Both, Left, Right };
  void feed(float l, float r, const DenoiseSink& out);
  void block(const DenoiseSink& out);
  void choose_side();

  Denoiser filter_;
  bool started_ = false;
  int64_t start_ = 0;   // where the piece began
  int64_t next_ = 0;    // the end of what was pushed
  int64_t blocks_ = 0;  // filtered since start_
  size_t fill_ = 0;     // frames waiting in left_ and right_
  float last_l_ = 0, last_r_ = 0;
  std::array<float, kDenoiseBlock> left_{}, right_{}, mono_{}, clean_{};
  std::array<float, size_t(kDenoiseBlock) * 2> stereo_{};
  // Which channels carry the voice, from each one's peaks over the last second. A microphone on one input of an
  // interface leaves the other silent: averaging the two would halve it.
  static constexpr size_t kPeaks = 100;
  std::array<float, kPeaks> peak_l_{}, peak_r_{};
  size_t peak_at_ = 0;
  Side side_ = Side::Both;
};

// RNNoise with the weights in `model` (res/rnnoise.bin), which must outlive the function. Empty when they are not
// usable. A copy shares the filter's state; use one per sound.
Denoiser make_rnnoise(const void* model, size_t bytes);

// A whole stereo sound through `filter`: the same length, in step with the original.
std::vector<float> denoise_all(const Denoiser& filter, const std::vector<float>& stereo);

}  // namespace javil
