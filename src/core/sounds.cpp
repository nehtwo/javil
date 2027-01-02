#include "core/sounds.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace javil {

namespace {

constexpr double kPeak = 0.5;  // of full scale at volume 1: -6 dBFS, the most any sound reaches
constexpr double kRms = 0.18;  // the level (-15 dBFS) the sounds are brought to, so a ding and a click feel alike

using Buf = std::vector<double>;

// Note frequencies in Hz.
constexpr double kC5 = 523.25, kG5 = 783.99, kC6 = 1046.50, kG6 = 1567.98;
// G major, G5 up to G6.
constexpr double kGMajor[] = {783.99, 880.00, 987.77, 1046.50, 1174.66, 1318.51, 1479.98, 1567.98};

size_t at_frame(double seconds, int rate) { return size_t(std::lround(seconds * rate)); }

// A raw square or pulse wave, its pitch gliding from f0 to f1 (exponentially) over `dur`. Ramps: a 3 ms attack, then
// `tau` of exponential decay (0: none), and the last few ms down to zero, so a note never clicks at either end.
// `ripple_hz` chops the level between full and 1 - ripple_depth (the film-wind whirr).
struct Tone {
  double t0, dur, f0, f1, duty = 0.5, amp = 1.0, tau = 0.0, ripple_hz = 0.0, ripple_depth = 0.0;
};

void add_tone(Buf& buf, int rate, const Tone& n) {
  const size_t a = at_frame(n.t0, rate), b = std::min(at_frame(n.t0 + n.dur, rate), buf.size());
  const double attack = std::min(0.003, n.dur / 4), release = std::min(0.004, n.dur / 4);
  double phase = 0.0;
  for (size_t i = a; i < b; ++i) {
    const double t = double(i - a) / rate;
    const double f = n.f0 == n.f1 ? n.f0 : n.f0 * std::pow(n.f1 / n.f0, t / n.dur);
    phase += f / rate;
    phase -= std::floor(phase);
    double env = t < attack ? t / attack : 1.0;
    if (n.tau > 0.0) env *= std::exp(-t / n.tau);
    if (n.dur - t < release) env *= std::max(0.0, (n.dur - t) / release);
    if (n.ripple_hz > 0.0) env *= std::fmod(t * n.ripple_hz, 1.0) < 0.5 ? 1.0 : 1.0 - n.ripple_depth;
    buf[i] += n.amp * env * (phase < n.duty ? 2.0 * (1.0 - n.duty) : -2.0 * n.duty);  // zero mean
  }
}

// A burst of 4-bit noise held for two samples (crunchy), roughed up by a little differencing, with a sharp decay.
void add_click(Buf& buf, int rate, double t0, double dur, double amp, double tau, uint32_t seed) {
  const size_t a = at_frame(t0, rate), b = std::min(at_frame(t0 + dur, rate), buf.size());
  const double attack = 0.0005, release = std::min(0.003, dur / 4);
  uint32_t x = seed ? seed : 1u;
  double held = 0.0, prev = 0.0;
  for (size_t i = a; i < b; ++i) {
    if ((i - a) % 2 == 0) {
      x ^= x << 13;  // xorshift32: the same noise on every run
      x ^= x >> 17;
      x ^= x << 5;
      held = std::round((double(x) / 4294967295.0 * 2.0 - 1.0) * 7.0) / 7.0;
    }
    const double v = held - 0.5 * prev;
    prev = held;
    const double t = double(i - a) / rate;
    double env = (t < attack ? t / attack : 1.0) * std::exp(-t / tau);
    if (dur - t < release) env *= std::max(0.0, (dur - t) / release);
    buf[i] += amp * env * v;
  }
}

// Mono mix -> 8-bit steps -> RMS of kRms (peak never above kPeak) * volume -> duplicated to both channels.
std::vector<int16_t> finish(const Buf& mono, double volume) {
  std::vector<int16_t> out(mono.size() * 2, 0);
  if (volume <= 0.0) return out;
  Buf crushed(mono.size());
  double peak = 0.0, sum = 0.0;
  for (size_t i = 0; i < mono.size(); ++i) {
    crushed[i] = std::round(mono[i] * 127.0) / 127.0;
    peak = std::max(peak, std::abs(crushed[i]));
    sum += crushed[i] * crushed[i];
  }
  if (peak <= 0.0) return out;
  const double rms = std::sqrt(sum / double(mono.size()));
  const double scale = volume * std::min(kPeak / peak, kRms / rms) * 32767.0;
  for (size_t i = 0; i < mono.size(); ++i) {
    const auto v = int16_t(std::clamp(std::lround(crushed[i] * scale), -32767L, 32767L));
    out[i * 2] = out[i * 2 + 1] = v;
  }
  return out;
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

// Two square notes, the second held longer and fading: the ding.
void ding(Buf& b, int rate, double first, double second) {
  add_tone(b, rate, {0.0, 0.070, first, first});
  add_tone(b, rate, {0.070, 0.150, second, second, 0.5, 1.0, 0.05});
}

}  // namespace

std::vector<int16_t> synth_sound(Sound s, int sample_rate, float volume) {
  if (sample_rate <= 0) return {};
  const int r = sample_rate;
  const double vol = std::clamp(double(volume), 0.0, 1.0);
  switch (s) {
    case Sound::RecordStart: {
      Buf b(at_frame(0.220, r), 0.0);
      ding(b, r, kC6, kG6);
      return finish(b, vol);
    }
    case Sound::RecordStop: {
      Buf b(at_frame(0.220, r), 0.0);
      ding(b, r, kG5, kC5);
      return finish(b, vol);
    }
    case Sound::ReplaySaved: {
      // The G major scale climbing an octave, 85 ms a note, then the top G held and fading.
      constexpr double kStep = 0.085;
      Buf b(at_frame(7 * kStep + 0.305, r), 0.0);
      for (int i = 0; i < 7; ++i) add_tone(b, r, {i * kStep, kStep, kGMajor[i], kGMajor[i], 0.25});
      add_tone(b, r, {7 * kStep, 0.305, kGMajor[7], kGMajor[7], 0.5, 1.0, 0.15});
      return finish(b, vol);
    }
    case Sound::Screenshot: {
      Buf b(at_frame(0.100, r), 0.0);
      add_click(b, r, 0.000, 0.022, 1.0, 0.006, 0x1234abcdu);
      add_tone(b, r, {0.000, 0.025, 110.0, 60.0, 0.5, 0.5, 0.008});  // the low thump of the mirror
      add_click(b, r, 0.075, 0.025, 0.7, 0.005, 0x9e3779b9u);
      return finish(b, vol);
    }
    case Sound::GifStart: {
      Buf b(at_frame(0.300, r), 0.0);
      add_click(b, r, 0.000, 0.016, 1.0, 0.005, 0x2545f491u);
      add_tone(b, r, {0.040, 0.260, 300.0, 1500.0, 0.25, 0.6, 0.0, 40.0, 0.5});
      return finish(b, vol);
    }
    case Sound::GifStop: {
      Buf b(at_frame(0.275, r), 0.0);
      add_tone(b, r, {0.000, 0.250, 1000.0, 220.0, 0.25, 0.6, 0.0, 40.0, 0.5});
      add_click(b, r, 0.255, 0.020, 0.9, 0.006, 0x6a09e667u);
      return finish(b, vol);
    }
    case Sound::Moment: {
      Buf b(at_frame(0.055, r), 0.0);
      add_tone(b, r, {0.000, 0.055, kG6, kG6, 0.5, 1.0, 0.012});
      return finish(b, vol);
    }
  }
  return {};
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
