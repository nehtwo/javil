#include "core/mic_denoise.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

#include "core/audio_mix.h"
#include "rnnoise.h"

namespace javil {
namespace {

constexpr float kLivePeak = 0.000316f;      // -70 dBFS: below it a channel counts as silent
constexpr int64_t kMaxFill = kMixRate;      // the longest gap filled with silence
constexpr float kRnnoiseScale = 32768.0f;   // it works on the 16-bit range
constexpr int kRnnoiseDelay = 960;

}  // namespace

DenoiseFramer::DenoiseFramer(Denoiser filter) : filter_(std::move(filter)) {}

void DenoiseFramer::push(int64_t at, const float* stereo, size_t frames, const DenoiseSink& out) {
  if (frames == 0) return;
  if (started_ && at - next_ > kMaxFill) flush(out);
  if (!started_) {
    started_ = true;
    start_ = next_ = at;
    blocks_ = 0;
    fill_ = 0;
  }
  if (at > next_) {
    const bool hold = at - next_ <= kSnapFrames;
    const float l = hold ? last_l_ : 0.0f, r = hold ? last_r_ : 0.0f;
    for (int64_t n = at - next_; n > 0; --n) feed(l, r, out);
  }
  for (int64_t i = next_ - at; i < int64_t(frames); ++i)
    feed(stereo ? stereo[i * 2] : 0.0f, stereo ? stereo[i * 2 + 1] : 0.0f, out);
}

void DenoiseFramer::flush(const DenoiseSink& out) {
  if (!started_) return;
  const int64_t end = next_;
  // Silence until the last frame pushed has come out; block() cuts what lies past `end`.
  const DenoiseSink cut = [&](int64_t at, const float* stereo, size_t frames) {
    if (at < end) out(at, stereo, size_t(std::min<int64_t>(int64_t(frames), end - at)));
  };
  while (start_ + blocks_ * kDenoiseBlock - filter_.delay < end) feed(0.0f, 0.0f, cut);
  started_ = false;
  fill_ = 0;
  last_l_ = last_r_ = 0.0f;
}

void DenoiseFramer::feed(float l, float r, const DenoiseSink& out) {
  left_[fill_] = last_l_ = l;
  right_[fill_] = last_r_ = r;
  ++next_;
  if (++fill_ == size_t(kDenoiseBlock)) block(out);
}

void DenoiseFramer::choose_side() {
  float l = 0, r = 0;
  for (size_t i = 0; i < size_t(kDenoiseBlock); ++i) {
    l = std::max(l, std::abs(left_[i]));
    r = std::max(r, std::abs(right_[i]));
  }
  peak_l_[peak_at_] = l;
  peak_r_[peak_at_] = r;
  peak_at_ = (peak_at_ + 1) % kPeaks;
  const bool live_l = *std::max_element(peak_l_.begin(), peak_l_.end()) >= kLivePeak;
  const bool live_r = *std::max_element(peak_r_.begin(), peak_r_.end()) >= kLivePeak;
  if (live_l || live_r) side_ = live_l && live_r ? Side::Both : live_l ? Side::Left : Side::Right;
}

void DenoiseFramer::block(const DenoiseSink& out) {
  choose_side();
  for (size_t i = 0; i < size_t(kDenoiseBlock); ++i)
    mono_[i] = side_ == Side::Left ? left_[i] : side_ == Side::Right ? right_[i] : (left_[i] + right_[i]) * 0.5f;
  filter_.block(clean_.data(), mono_.data());
  const int64_t at = start_ + blocks_ * kDenoiseBlock - filter_.delay;
  ++blocks_;
  fill_ = 0;
  if (at < start_) return;  // the filter's start-up, or the end of the piece before
  for (size_t i = 0; i < size_t(kDenoiseBlock); ++i) stereo_[i * 2] = stereo_[i * 2 + 1] = clean_[i];
  out(at, stereo_.data(), size_t(kDenoiseBlock));
}

Denoiser make_rnnoise(const void* model, size_t bytes) {
  if (!model || bytes == 0 || bytes > size_t(INT32_MAX)) return {};
  struct Filter {
    std::unique_ptr<RNNModel, void (*)(RNNModel*)> weights{nullptr, rnnoise_model_free};
    std::unique_ptr<DenoiseState, void (*)(DenoiseState*)> state{nullptr, rnnoise_destroy};  // goes first
    std::array<float, kDenoiseBlock> in{};
  };
  auto f = std::make_shared<Filter>();
  f->weights.reset(rnnoise_model_from_buffer(model, int(bytes)));
  f->state.reset(rnnoise_create(f->weights.get()));
  if (!f->state || rnnoise_get_frame_size() != kDenoiseBlock) return {};
  auto block = [f](float* out, const float* in) {
    for (size_t i = 0; i < f->in.size(); ++i) f->in[i] = in[i] * kRnnoiseScale;
    rnnoise_process_frame(f->state.get(), out, f->in.data());
    for (size_t i = 0; i < f->in.size(); ++i) out[i] /= kRnnoiseScale;
  };
  return {std::move(block), kRnnoiseDelay};
}

std::vector<float> denoise_all(const Denoiser& filter, const std::vector<float>& stereo) {
  std::vector<float> out(stereo.size() / 2 * 2, 0.0f);
  const DenoiseSink keep = [&](int64_t at, const float* s, size_t frames) {
    std::copy(s, s + frames * 2, out.begin() + ptrdiff_t(at) * 2);
  };
  DenoiseFramer framer(filter);
  framer.push(0, stereo.data(), stereo.size() / 2, keep);
  framer.flush(keep);
  return out;
}

}  // namespace javil
