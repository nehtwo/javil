#include "core/chime.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace javil {

namespace {

constexpr double kSeconds = 1.2;       // envelope (about 1 s) plus the echo tail
constexpr double kAttack = 0.03;       // quadratic: no click at the start
constexpr double kDecay = 2.2;         // per second
constexpr double kReleaseFrom = 0.80;  // the pad fades to nothing between here and kReleaseTo
constexpr double kReleaseTo = 1.00;
constexpr double kFadeOut = 0.06;      // last part of the buffer, so the echo tail ends at zero
constexpr double kOpenTime = 0.15;     // low-pass 500 Hz -> 2.8 kHz
constexpr double kSettleTime = 0.12;   // then towards 900 Hz
constexpr double kEchoDelay = 0.14;
constexpr double kEchoFeedback = 0.32;
static_assert(kFadeOut < kEchoDelay, "the echo must not read back faded samples");
constexpr double kNotes[] = {164.81, 246.94, 311.13, 369.99, 415.30};  // E3 B3 D#4 F#4 G#4
constexpr double kDetuneCents = 7.0;

// Band-limited sawtooth step (PolyBLEP) for phase `p` in [0,1) advancing by `dp` per sample.
double poly_blep(double p, double dp) {
  if (p < dp) {
    const double t = p / dp;
    return t + t - t * t - 1.0;
  }
  if (p > 1.0 - dp) {
    const double t = (p - 1.0) / dp;
    return t * t + t + t + 1.0;
  }
  return 0.0;
}

struct Saw {
  double phase, step;
  double next() {
    const double v = 2.0 * phase - 1.0 - poly_blep(phase, step);
    phase += step;
    if (phase >= 1.0) phase -= 1.0;
    return v;
  }
};

double envelope(double t) {
  double e = t < kAttack ? (t / kAttack) * (t / kAttack) : 1.0;
  e *= std::exp(-kDecay * t);
  if (t >= kReleaseTo) return 0.0;
  if (t > kReleaseFrom) e *= 0.5 + 0.5 * std::cos(std::numbers::pi * (t - kReleaseFrom) / (kReleaseTo - kReleaseFrom));
  return e;
}

double cutoff_hz(double t) {
  if (t < kOpenTime) return 500.0 * std::pow(2800.0 / 500.0, t / kOpenTime);
  return 900.0 + (2800.0 - 900.0) * std::exp(-(t - kOpenTime) / kSettleTime);
}

void put_u16(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v & 0xFF));
  out.push_back(uint8_t((v >> 8) & 0xFF));
}
void put_u32(std::vector<uint8_t>& out, uint32_t v) {
  put_u16(out, v & 0xFFFF);
  put_u16(out, v >> 16);
}
void put_tag(std::vector<uint8_t>& out, const char* tag) { out.insert(out.end(), tag, tag + 4); }

}  // namespace

std::vector<int16_t> synth_chime(int sample_rate, float volume) {
  const size_t frames = size_t(std::lround(kSeconds * sample_rate));
  std::vector<int16_t> out(frames * 2, 0);
  const double vol = std::clamp(double(volume), 0.0, 1.0);
  if (vol <= 0.0 || sample_rate <= 0) return out;

  // Each note is a pair of saws at -7 and +7 cents; the flat one leans left, the sharp one right.
  std::vector<Saw> flat, sharp;
  for (size_t i = 0; i < std::size(kNotes); ++i) {
    const double f = kNotes[i];
    const double down = f * std::pow(2.0, -kDetuneCents / 1200.0), up = f * std::pow(2.0, kDetuneCents / 1200.0);
    flat.push_back({0.11 * double(i), down / sample_rate});  // fixed, spread-out start phases
    sharp.push_back({0.5 + 0.17 * double(i), up / sample_rate});
  }

  const size_t delay = size_t(std::lround(kEchoDelay * sample_rate));
  std::vector<double> mix(frames * 2, 0.0);
  double lp_l = 0.0, lp_r = 0.0;
  const double norm = 1.0 / double(std::size(kNotes));
  for (size_t n = 0; n < frames; ++n) {
    const double t = double(n) / sample_rate;
    double l = 0.0, r = 0.0;
    for (size_t i = 0; i < flat.size(); ++i) {
      const double a = flat[i].next(), b = sharp[i].next();
      l += 0.65 * a + 0.35 * b;
      r += 0.35 * a + 0.65 * b;
    }
    const double env = envelope(t) * norm;
    const double k = 1.0 - std::exp(-2.0 * std::numbers::pi * cutoff_hz(t) / sample_rate);  // one-pole low-pass
    lp_l += k * (l * env - lp_l);
    lp_r += k * (r * env - lp_r);
    double yl = lp_l, yr = lp_r;
    if (n >= delay) {  // echo with feedback: y[n] = x[n] + 0.32 y[n - d]
      yl += kEchoFeedback * mix[(n - delay) * 2];
      yr += kEchoFeedback * mix[(n - delay) * 2 + 1];
    }
    // The last kFadeOut seconds fade to zero. The echo never reads them back (kFadeOut < kEchoDelay).
    const double left = double(frames - n) / sample_rate;
    if (left < kFadeOut) {
      const double g = 0.5 - 0.5 * std::cos(std::numbers::pi * left / kFadeOut);
      yl *= g;
      yr *= g;
    }
    mix[n * 2] = yl;
    mix[n * 2 + 1] = yr;
  }

  double peak = 0.0;
  for (double v : mix) peak = std::max(peak, std::abs(v));
  if (peak <= 0.0) return out;
  const double scale = vol * 32767.0 / peak;
  for (size_t i = 0; i < mix.size(); ++i)
    out[i] = int16_t(std::clamp(std::lround(mix[i] * scale), -32767L, 32767L));
  return out;
}

std::vector<uint8_t> make_wav(const std::vector<int16_t>& stereo, int sample_rate) {
  const uint32_t data_bytes = uint32_t(stereo.size() * sizeof(int16_t));
  std::vector<uint8_t> out;
  out.reserve(44 + data_bytes);
  put_tag(out, "RIFF");
  put_u32(out, 36 + data_bytes);
  put_tag(out, "WAVE");
  put_tag(out, "fmt ");
  put_u32(out, 16);
  put_u16(out, 1);  // PCM
  put_u16(out, 2);
  put_u32(out, uint32_t(sample_rate));
  put_u32(out, uint32_t(sample_rate) * 4);  // bytes per second
  put_u16(out, 4);                          // block align
  put_u16(out, 16);
  put_tag(out, "data");
  put_u32(out, data_bytes);
  const size_t at = out.size();
  out.resize(at + data_bytes);
  if (data_bytes) std::memcpy(out.data() + at, stereo.data(), data_bytes);  // little-endian host
  return out;
}

}  // namespace javil
