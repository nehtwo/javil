#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <memory>
#include <vector>

#include "check.h"
#include "core/audio_mix.h"
#include "core/mic_denoise.h"
#include "core/mic_spectrum.h"
#include "media/mic_dpdfnet.h"

using namespace javil;

namespace {

// A filter that only delays, as the real ones do: whatever the framer gives back must then be the input itself.
Denoiser delay_only(int delay = 960) {
  auto held = std::make_shared<std::deque<float>>(size_t(delay), 0.0f);
  auto block = [held](float* out, const float* in) {
    held->insert(held->end(), in, in + kDenoiseBlock);
    std::copy(held->begin(), held->begin() + kDenoiseBlock, out);
    held->erase(held->begin(), held->begin() + kDenoiseBlock);
  };
  return {block, delay};
}

float tone(int64_t i) { return 0.25f + float(i % 977) / 4096.0f; }  // exact in float, never silent

std::vector<float> stereo_tone(int64_t from, size_t frames) {
  std::vector<float> v(frames * 2);
  for (size_t i = 0; i < frames; ++i) v[i * 2] = v[i * 2 + 1] = tone(from + int64_t(i));
  return v;
}

// What the sink got, by timeline frame; checks that pieces follow one another and both channels match.
struct Timeline {
  std::vector<int64_t> at;
  std::vector<float> v;
  bool ordered = true, same = true;
  DenoiseSink sink() {
    return [this](int64_t start, const float* s, size_t n) {
      for (size_t i = 0; i < n; ++i) {
        const int64_t t = start + int64_t(i);
        if (!at.empty() && t <= at.back()) ordered = false;
        if (s[i * 2] != s[i * 2 + 1]) same = false;
        at.push_back(t);
        v.push_back(s[i * 2]);
      }
    };
  }
  float value(int64_t t) const {
    const auto it = std::lower_bound(at.begin(), at.end(), t);
    return it != at.end() && *it == t ? v[size_t(it - at.begin())] : -99.0f;
  }
};

std::vector<char> model_file(const char* path = JAVIL_RNNOISE_BIN) {
  std::vector<char> b;
  FILE* f = nullptr;
  if (fopen_s(&f, path, "rb") != 0 || !f) return b;
  fseek(f, 0, SEEK_END);
  b.resize(size_t(ftell(f)));
  fseek(f, 0, SEEK_SET);
  if (fread(b.data(), 1, b.size(), f) != b.size()) b.clear();
  fclose(f);
  return b;
}

double level(const std::vector<float>& stereo, size_t from, size_t to) {
  double sum = 0;
  for (size_t i = from; i < to; ++i) sum += double(stereo[i * 2]) * stereo[i * 2];
  return 10.0 * std::log10(sum / double(to - from) + 1e-20);
}

}  // namespace

TEST(denoise_framer_keeps_every_frame_in_place_for_any_packet_size) {
  for (int delay : {0, 480, 960, 2400}) {
    for (size_t packet : {size_t(1), size_t(441), size_t(480), size_t(1000)}) {
      DenoiseFramer f(delay_only(delay));
      Timeline t;
      const int64_t start = 1234, total = 5003;  // not a whole number of blocks
      for (int64_t i = 0; i < total; i += int64_t(packet)) {
        const size_t n = size_t(std::min<int64_t>(int64_t(packet), total - i));
        f.push(start + i, stereo_tone(i, n).data(), n, t.sink());
      }
      f.flush(t.sink());
      CHECK_EQ(int64_t(t.at.size()), total);
      CHECK(t.ordered && t.same);
      CHECK_EQ(t.at.front(), start);
      CHECK_EQ(t.at.back(), start + total - 1);
      bool equal = true;
      for (int64_t i = 0; i < total; ++i) equal = equal && t.v[size_t(i)] == tone(i);
      CHECK(equal);
    }
  }
}

TEST(denoise_framer_drops_overlap) {
  DenoiseFramer f(delay_only());
  Timeline t;
  f.push(0, stereo_tone(0, 1000).data(), 1000, t.sink());
  f.push(997, stereo_tone(997, 1000).data(), 1000, t.sink());  // 3 frames again
  f.push(500, stereo_tone(500, 100).data(), 100, t.sink());    // all of it already there
  f.flush(t.sink());
  CHECK_EQ(t.at.size(), size_t(1997));
  CHECK(t.ordered);
  CHECK(t.value(996) == tone(996) && t.value(997) == tone(997) && t.value(1996) == tone(1996));
}

TEST(denoise_framer_holds_the_last_sample_over_clock_drift) {
  DenoiseFramer f(delay_only());
  Timeline t;
  f.push(0, stereo_tone(0, 480).data(), 480, t.sink());
  f.push(481, stereo_tone(481, 480).data(), 480, t.sink());
  f.flush(t.sink());
  CHECK_EQ(t.at.size(), size_t(961));
  CHECK(t.value(480) == tone(479));  // not a zero, which would click
  CHECK(t.value(481) == tone(481));
}

TEST(denoise_framer_fills_a_short_gap_with_silence) {
  DenoiseFramer f(delay_only());
  Timeline t;
  const int64_t back = 480 + kMixRate / 2;
  f.push(0, stereo_tone(0, 480).data(), 480, t.sink());
  f.push(back, stereo_tone(back, 700).data(), 700, t.sink());
  f.flush(t.sink());
  CHECK_EQ(int64_t(t.at.size()), back + 700);
  CHECK(t.value(479) == tone(479) && t.value(480) == 0.0f && t.value(back - 1) == 0.0f);
  CHECK(t.value(back) == tone(back) && t.value(back + 699) == tone(back + 699));
}

TEST(denoise_framer_starts_again_after_a_long_gap) {
  DenoiseFramer f(delay_only());
  Timeline t;
  const int64_t back = 700 + 3 * kMixRate;
  f.push(0, stereo_tone(0, 700).data(), 700, t.sink());
  f.push(back, stereo_tone(back, 700).data(), 700, t.sink());
  f.flush(t.sink());
  CHECK_EQ(t.at.size(), size_t(1400));  // nothing in between
  CHECK(t.ordered);
  CHECK(t.value(699) == tone(699) && t.value(back) == tone(back) && t.value(back + 699) == tone(back + 699));
}

TEST(denoise_framer_takes_null_as_silence_and_flushes_nothing_when_empty) {
  DenoiseFramer f(delay_only());
  Timeline t;
  f.flush(t.sink());
  f.push(10, nullptr, 0, t.sink());
  f.flush(t.sink());
  CHECK(t.at.empty());
  f.push(10, nullptr, 600, t.sink());
  f.flush(t.sink());
  f.flush(t.sink());
  CHECK_EQ(t.at.size(), size_t(600));
  CHECK(t.value(10) == 0.0f && t.value(609) == 0.0f);
}

TEST(denoise_framer_keeps_the_level_of_a_one_sided_microphone) {
  auto run = [](float l, float r) {
    std::vector<float> in(4800 * 2);
    for (size_t i = 0; i < 4800; ++i) in[i * 2] = l, in[i * 2 + 1] = r;
    return denoise_all(delay_only(), in)[4000 * 2];
  };
  CHECK(run(0.5f, 0.0f) == 0.5f);
  CHECK(run(0.0f, 0.5f) == 0.5f);
  CHECK(run(0.5f, 0.0001f) == 0.5f);  // -80 dBFS: only the interface's own noise
  CHECK(run(0.5f, 0.25f) == 0.375f);  // both live: the average
}

TEST(denoise_framer_keeps_its_side_while_both_are_quiet) {
  DenoiseFramer f(delay_only());
  Timeline t;
  std::vector<float> loud(480 * 2), quiet(size_t(kMixRate) * 2 * 2);
  for (size_t i = 0; i < 480; ++i) loud[i * 2] = 0.5f;
  for (size_t i = 0; i < quiet.size(); i += 2) quiet[i] = 0.0002f;
  f.push(0, loud.data(), 480, t.sink());
  f.push(480, quiet.data(), quiet.size() / 2, t.sink());
  f.flush(t.sink());
  CHECK(t.v.back() == 0.0002f);
}

TEST(rnnoise_quiets_steady_noise) {
  const std::vector<char> model = model_file();
  CHECK(!model.empty());
  const Denoiser fn = make_rnnoise(model.data(), model.size());
  CHECK(bool(fn));
  if (!fn) return;
  std::vector<float> in(size_t(kMixRate) * 3 * 2);
  uint32_t seed = 1;
  for (size_t i = 0; i < in.size(); i += 2) {
    seed = seed * 1664525u + 1013904223u;
    in[i] = in[i + 1] = (float(seed >> 16) / 65536.0f - 0.5f) * 0.02f;
  }
  const std::vector<float> out = denoise_all(fn, in);
  CHECK_EQ(out.size(), in.size());
  CHECK(level(out, kMixRate, kMixRate * 3) < level(in, kMixRate, kMixRate * 3) - 20.0);
}

TEST(rnnoise_runs_on_weights_at_any_4_byte_address) {  // a resource in the exe has no more than that
  const std::vector<char> model = model_file();
  std::vector<char> moved(model.size() + 32);
  char* at = moved.data();
  while (reinterpret_cast<uintptr_t>(at) % 16 != 4) ++at;
  std::copy(model.begin(), model.end(), at);
  const Denoiser a = make_rnnoise(model.data(), model.size()), b = make_rnnoise(at, model.size());
  CHECK(a && b);
  if (!a || !b) return;
  std::vector<float> in(size_t(kMixRate) * 2);
  for (size_t i = 0; i < in.size(); i += 2) in[i] = in[i + 1] = std::sin(float(i) * 0.02f) * 0.2f;
  CHECK(denoise_all(a, in) == denoise_all(b, in));
}

TEST(rnnoise_keeps_a_click_in_place) {
  const std::vector<char> model = model_file();
  const Denoiser fn = make_rnnoise(model.data(), model.size());
  CHECK(bool(fn));
  if (!fn) return;
  std::vector<float> in(size_t(kMixRate) * 2, 0.0f);
  in[24000 * 2] = in[24000 * 2 + 1] = 0.6f;
  const std::vector<float> out = denoise_all(fn, in);
  size_t peak = 0;
  for (size_t i = 0; i < out.size(); i += 2)
    if (std::abs(out[i]) > std::abs(out[peak])) peak = i;
  CHECK(out[peak] != 0.0f);
  CHECK(std::abs(int64_t(peak / 2) - 24000) <= kSnapFrames);
}

TEST(rnnoise_refuses_a_broken_model) {
  const std::vector<char> model = model_file();
  CHECK(!make_rnnoise(nullptr, 0));
  CHECK(!make_rnnoise(model.data(), model.size() / 2));
  const std::vector<char> junk(4096, 'x');
  CHECK(!make_rnnoise(junk.data(), junk.size()));
}

TEST(mic_spectrum_gives_the_sound_back) {
  MicSpectrum s;
  std::vector<float> in(480 * 8), out(in.size()), bins(size_t(kSpectrumBins) * 2);
  for (size_t i = 0; i < in.size(); ++i) in[i] = tone(int64_t(i)) - 0.35f;
  for (size_t i = 0; i < in.size(); i += 480) {
    s.analyse(&in[i], bins.data());
    s.synthesise(bins.data(), &out[i]);
  }
  float worst = 0;
  for (size_t i = 480; i < in.size(); ++i) worst = std::max(worst, std::abs(out[i] - in[i - 480]));
  CHECK(worst < 1e-5f);
}

TEST(mic_spectrum_puts_a_tone_in_its_bin) {
  MicSpectrum s;
  std::vector<float> in(960), bins(size_t(kSpectrumBins) * 2);
  for (size_t i = 0; i < in.size(); ++i) in[i] = std::cos(float(i) * 2.0f * 3.14159265f * 1000.0f / 48000.0f);
  s.analyse(&in[0], bins.data());
  s.analyse(&in[480], bins.data());
  size_t loudest = 0;
  auto size = [&](size_t k) { return std::hypot(bins[2 * k], bins[2 * k + 1]); };
  for (size_t k = 0; k < size_t(kSpectrumBins); ++k)
    if (size(k) > size(loudest)) loudest = k;
  CHECK_EQ(loudest, size_t(20));  // 50 Hz each
}

namespace {
struct Mta {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~Mta() {
    if (SUCCEEDED(hr)) CoUninitialize();
  }
};

// Pulses of a gliding pitch through the resonances of changing vowels, five syllables a second: enough like speech for
// the model to keep. (It takes a steady buzz for noise.) Stereo; two seconds on, one off.
std::vector<float> made_up_voice(size_t frames) {
  static constexpr float kVowels[][3] = {{730, 1090, 2440}, {270, 2290, 3010}, {300, 870, 2240}, {530, 1840, 2480}, {570, 840, 2410}};
  std::vector<float> v(frames * 2);
  float y1[3]{}, y2[3]{}, phase = 0;
  for (size_t i = 0; i < frames; ++i) {
    const float t = float(i) / 48000.0f;
    const size_t syllable = i / 9600;
    phase += (120.0f + 25.0f * std::sin(t * 4.1f) + 10.0f * std::sin(t * 13.0f)) / 48000.0f;
    float x = 0;
    if (phase >= 1.0f) phase -= 1.0f, x = 1.0f;
    float sum = 0;
    for (int f = 0; f < 3; ++f) {
      const float r = std::exp(-3.14159265f * float(60 + 40 * f) / 48000.0f);
      const float y = x + 2.0f * r * std::cos(2.0f * 3.14159265f * kVowels[syllable % 5][f] / 48000.0f) * y1[f] - r * r * y2[f];
      y2[f] = y1[f];
      y1[f] = y;
      sum += y / float(1 + f);
    }
    const float open = std::sin(3.14159265f * float(i % 9600) / 9600.0f);
    v[i * 2] = v[i * 2 + 1] = i / 48000 % 3 == 2 ? 0.0f : sum * open * 0.01f;
  }
  return v;
}
}  // namespace

// These two need a Windows whose machine learning engine runs the model, as every up-to-date Windows 11 should.
TEST(dpdfnet_quiets_noise_and_keeps_a_voice_like_sound_in_place) {
  Mta com;
  const std::vector<char> model = model_file(JAVIL_DPDFNET_ONNX);
  const Denoiser fn = make_dpdfnet(model.data(), model.size());
  CHECK(bool(fn));
  if (!fn) return;
  CHECK_EQ(fn.delay, 2400);
  // Two seconds of made-up syllables, then one of nothing, twice, in steady noise.
  const size_t second = size_t(kMixRate);
  std::vector<float> in = made_up_voice(second * 6), voice = in;
  uint32_t seed = 1;
  for (size_t i = 0; i < in.size(); i += 2) {
    seed = seed * 1664525u + 1013904223u;
    in[i] += (float(seed >> 16) / 65536.0f - 0.5f) * 0.02f;
    in[i + 1] = in[i];
  }
  const std::vector<float> out = denoise_all(fn, in);
  CHECK_EQ(out.size(), in.size());
  CHECK(level(out, second * 5 + 12000, second * 6) < level(in, second * 5 + 12000, second * 6) - 20.0);
  CHECK(level(out, second * 3, second * 5) > level(in, second * 3, second * 5) - 6.0);
  double best = -1e9;
  int best_shift = 0;
  for (int shift = -480; shift <= 480; ++shift) {
    double sum = 0;
    for (int i = kMixRate * 3; i < kMixRate * 5 - 480; ++i) sum += double(out[size_t(i + shift) * 2]) * voice[size_t(i) * 2];
    if (sum > best) best = sum, best_shift = shift;
  }
  CHECK(std::abs(best_shift) <= kSnapFrames);
}

TEST(dpdfnet_refuses_a_broken_model) {
  Mta com;
  const std::vector<char> model = model_file(JAVIL_DPDFNET_ONNX);
  CHECK(!make_dpdfnet(nullptr, 0));
  CHECK(!make_dpdfnet(model.data(), model.size() / 2));
  const std::vector<char> junk(4096, 'x');
  CHECK(!make_dpdfnet(junk.data(), junk.size()));
}
