#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "check.h"
#include "core/sounds.h"

using namespace javil;

namespace {

constexpr int kRate = 48000;
constexpr Sound kAll[] = {Sound::RecordStart, Sound::RecordStop, Sound::ReplaySaved,
                          Sound::Screenshot,  Sound::GifStart,   Sound::GifStop,
                          Sound::Moment};

int peak_of(const std::vector<int16_t>& s) {
  int p = 0;
  for (int16_t v : s) p = std::max(p, std::abs(int(v)));
  return p;
}

double ms_of(const std::vector<int16_t>& s) { return double(s.size() / 2) * 1000.0 / kRate; }

// Zero crossings of the left channel between two times (ms).
int crossings(const std::vector<int16_t>& s, double from_ms, double to_ms) {
  const size_t a = size_t(from_ms * kRate / 1000.0), b = std::min(size_t(to_ms * kRate / 1000.0), s.size() / 2);
  int n = 0;
  for (size_t i = a + 1; i < b; ++i)
    if ((s[(i - 1) * 2] < 0) != (s[i * 2] < 0)) ++n;
  return n;
}

}  // namespace

TEST(sounds_are_stereo_deterministic_and_nonempty) {
  for (Sound k : kAll) {
    const auto a = synth_sound(k, kRate, 1.0f);
    CHECK(!a.empty());
    CHECK_EQ(a.size() % 2, size_t(0));
    CHECK(a == synth_sound(k, kRate, 1.0f));
  }
}

TEST(sounds_have_the_designed_lengths) {
  struct Bound { Sound k; double lo, hi; };
  const Bound b[] = {{Sound::RecordStart, 150, 250}, {Sound::RecordStop, 150, 250}, {Sound::ReplaySaved, 850, 950},
                     {Sound::Screenshot, 80, 160},   {Sound::GifStart, 250, 350},   {Sound::GifStop, 250, 350},
                     {Sound::Moment, 40, 90}};
  for (const Bound& x : b) {
    const double ms = ms_of(synth_sound(x.k, kRate, 1.0f));
    CHECK(ms >= x.lo && ms <= x.hi);
  }
}

TEST(sounds_peak_is_at_most_minus_six_db_and_never_clips) {
  for (Sound k : kAll) {
    const int p = peak_of(synth_sound(k, kRate, 1.0f));
    CHECK(p <= 16400);  // 0.5 of full scale
    CHECK(p >= 4000);
  }
}

TEST(sounds_have_a_similar_rms_and_no_dc_offset) {
  for (Sound k : kAll) {
    const auto s = synth_sound(k, kRate, 1.0f);
    double sum = 0.0, sq = 0.0;
    for (size_t i = 0; i < s.size(); i += 2) {
      sum += s[i];
      sq += double(s[i]) * s[i];
    }
    const double n = double(s.size() / 2), mean = sum / n, rms = std::sqrt(sq / n);
    CHECK(std::abs(mean) < 0.01 * 32767.0);  // centred: no thump at note edges
    CHECK(rms < 0.2 * 32767.0);
    // About -15 dBFS for the tones and the whirrs; the shutter is mostly silence, so its peak limit comes first.
    if (k != Sound::Screenshot && k != Sound::Moment) CHECK(rms > 0.15 * 32767.0);
  }
}

TEST(sounds_volume_scales_linearly_and_zero_is_silent) {
  for (Sound k : kAll) {
    const int full = peak_of(synth_sound(k, kRate, 1.0f)), half = peak_of(synth_sound(k, kRate, 0.5f));
    CHECK(std::abs(half * 2 - full) <= 4);
    for (int16_t v : synth_sound(k, kRate, 0.0f)) CHECK_EQ(int(v), 0);
  }
  CHECK_EQ(peak_of(synth_sound(Sound::RecordStart, kRate, 2.0f)), peak_of(synth_sound(Sound::RecordStart, kRate, 1.0f)));
}

TEST(sounds_start_and_end_without_a_jump) {  // short ramps: no hard click at the buffer edges
  for (Sound k : kAll) {
    const auto s = synth_sound(k, kRate, 1.0f);
    CHECK(std::abs(int(s[0])) < 4000);
    CHECK(std::abs(int(s[s.size() - 2])) < 2500);
  }
}

TEST(record_stop_is_the_start_sound_but_lower) {
  const auto up = synth_sound(Sound::RecordStart, kRate, 1.0f), down = synth_sound(Sound::RecordStop, kRate, 1.0f);
  CHECK(crossings(down, 5, 65) < crossings(up, 5, 65) * 0.9);      // first notes: G5 below C6
  CHECK(crossings(down, 90, 150) < crossings(up, 90, 150) * 0.6);  // second notes: C5 below G6
  CHECK(crossings(up, 90, 150) > crossings(up, 5, 65) * 1.2);      // start rises
  CHECK(crossings(down, 90, 150) < crossings(down, 5, 65) * 0.9);  // stop falls
}

TEST(the_sounds_are_all_different) {
  for (size_t i = 0; i < std::size(kAll); ++i)
    for (size_t j = i + 1; j < std::size(kAll); ++j)
      CHECK(synth_sound(kAll[i], kRate, 1.0f) != synth_sound(kAll[j], kRate, 1.0f));
}

TEST(shutter_is_two_clicks_with_a_gap) {  // loud in the first 25 ms and again around 75 ms, near silent between
  const auto s = synth_sound(Sound::Screenshot, kRate, 1.0f);
  auto peak_in = [&](double a, double b) {
    int p = 0;
    for (size_t i = size_t(a * kRate / 1000.0) * 2; i < std::min(size_t(b * kRate / 1000.0) * 2, s.size()); ++i)
      p = std::max(p, std::abs(int(s[i])));
    return p;
  };
  CHECK(peak_in(0, 25) > 8000);
  CHECK(peak_in(75, 100) > 3000);
  CHECK(peak_in(45, 70) < peak_in(0, 25) / 4);
}

TEST(gif_sounds_are_a_click_and_a_whirr_in_opposite_orders) {
  const auto a = synth_sound(Sound::GifStart, kRate, 1.0f), b = synth_sound(Sound::GifStop, kRate, 1.0f);
  // Start: the click first, so the first 12 ms hold more crossings (noise) than the pitched sweep right after it.
  CHECK(crossings(a, 0, 12) > crossings(a, 60, 72) * 2);
  // Stop: the click last.
  const double end = ms_of(b);
  CHECK(crossings(b, end - 12, end) > crossings(b, end - 90, end - 78) * 2);
  // The start whirr rises, the stop whirr falls.
  CHECK(crossings(a, 200, 260) > crossings(a, 60, 120));
  CHECK(crossings(b, 150, 210) < crossings(b, 10, 70));
}

TEST(wav_header) {
  auto w = make_wav(std::vector<int16_t>(4, 0), 48000);
  CHECK(memcmp(w.data(), "RIFF", 4) == 0 && memcmp(w.data()+8, "WAVE", 4) == 0); CHECK_EQ(w.size(), 44u + 8u);
}
TEST(wav_header_fields) {  // PCM, 2 channels, 16-bit, the given rate; RIFF and data sizes match the payload
  auto w = make_wav(std::vector<int16_t>{1, -1, 2, -2}, 44100);
  auto u16 = [&](size_t at) { return unsigned(w[at] | (w[at + 1] << 8)); };
  auto u32 = [&](size_t at) { return unsigned(u16(at) | (u16(at + 2) << 16)); };
  CHECK(memcmp(w.data() + 12, "fmt ", 4) == 0 && memcmp(w.data() + 36, "data", 4) == 0);
  CHECK_EQ(u32(4), 36u + 8u);
  CHECK_EQ(u16(20), 1u);  // PCM
  CHECK_EQ(u16(22), 2u);
  CHECK_EQ(u32(24), 44100u);
  CHECK_EQ(u32(28), 44100u * 4u);
  CHECK_EQ(u16(32), 4u);
  CHECK_EQ(u16(34), 16u);
  CHECK_EQ(u32(40), 8u);
  CHECK_EQ(int16_t(u16(46)), int16_t(-1));
}

TEST(replay_saved_climbs_the_g_major_scale) {  // G5 A5 B5 C6 D6 E6 F#6, 85 ms each, then G6 held
  const auto s = synth_sound(Sound::ReplaySaved, kRate, 1.0f);
  const double hz[] = {783.99, 880.00, 987.77, 1046.50, 1174.66, 1318.51, 1479.98, 1567.98};
  for (int i = 0; i < 8; ++i) {
    const double from = i * 85.0 + 10.0, to = i * 85.0 + 75.0;  // inside the note, clear of its ramps
    const double measured = crossings(s, from, to) / 2.0 / ((to - from) / 1000.0);
    CHECK(std::abs(measured - hz[i]) < hz[i] * 0.03);
  }
}
