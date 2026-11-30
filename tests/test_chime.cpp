#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "check.h"
#include "core/chime.h"

using namespace javil;

TEST(chime_shape) {
  auto s = synth_chime(48000, 1.0f); CHECK_EQ(s.size(), 57600u*2);   // 1.2 s stereo
  int peak = 0; for (auto v : s) peak = std::max(peak, std::abs((int)v));
  CHECK(peak <= 32767 && peak >= 16000);
  auto q = synth_chime(48000, 0.3f); int qp = 0; for (auto v : q) qp = std::max(qp, std::abs((int)v)); CHECK(qp <= 9831);
  for (auto v : synth_chime(48000, 0.0f)) CHECK_EQ(v, 0);
  CHECK(synth_chime(48000, 1.0f) == s);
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
TEST(chime_starts_and_ends_quiet) {  // no click: the first and last 5 ms are near silence
  auto s = synth_chime(48000, 1.0f);
  int head = 0, tail = 0;
  for (size_t i = 0; i < 480; ++i) head = std::max(head, std::abs((int)s[i]));
  for (size_t i = s.size() - 480; i < s.size(); ++i) tail = std::max(tail, std::abs((int)s[i]));
  CHECK(head < 3000);
  CHECK(tail < 300);
}
TEST(chime_is_stereo_and_not_identical_channels) {  // the detuned pair is spread across the two channels
  auto s = synth_chime(48000, 1.0f);
  bool differ = false;
  for (size_t i = 0; i + 1 < s.size() && !differ; i += 2) differ = s[i] != s[i + 1];
  CHECK(differ);
}
