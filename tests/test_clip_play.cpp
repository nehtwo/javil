#include <cmath>
#include <vector>

#include "check.h"
#include "core/clip_play.h"

using namespace javil;

namespace {

using Sound = std::vector<float>;  // interleaved stereo
constexpr size_t kFrames = 1000;

Sound flat(float v) { return Sound(kFrames * 2, v); }
Sound wave(float v) {
  Sound s;
  for (size_t i = 0; i < kFrames * 2; ++i) s.push_back(v * std::sin(float(i) * 0.05f));
  return s;
}
Sound run(TrackMixer& m, const std::vector<Sound>& tracks, const std::vector<bool>& on) {
  std::vector<const float*> p;
  for (const Sound& t : tracks) p.push_back(t.data());
  Sound out(kFrames * 2, 9.0f);
  m.mix(p, on, kFrames, out.data());
  return out;
}

}  // namespace

TEST(mixer_all_on_is_the_mix) {
  TrackMixer m;
  const std::vector<Sound> t{wave(0.7f), wave(0.2f), wave(0.1f)};  // the mix has more than its parts
  CHECK(run(m, t, {false, true, true}) == t[0]);
  CHECK(run(m, t, {true, true, true}) == t[0]);
}

TEST(mixer_one_off_sums_the_rest) {
  TrackMixer m;
  const std::vector<Sound> t{flat(0.9f), flat(0.25f), flat(0.5f), flat(0.125f)};
  run(m, t, {true, true, true, true});
  CHECK(run(m, t, {true, true, false, true})[kFrames * 2 - 1] == 0.375f);
  CHECK(run(m, t, {true, true, false, true}) == flat(0.375f));
  TrackMixer loud;
  CHECK(run(loud, {flat(0.1f), flat(0.8f), flat(0.9f), flat(0)}, {true, true, true, false}) == flat(1.0f));
  CHECK(run(loud, {flat(0.1f), flat(-0.8f), flat(-0.9f), flat(0)}, {true, true, true, false}) == flat(-1.0f));
}

TEST(mixer_none_on_is_silent) {
  TrackMixer m;
  CHECK(run(m, {flat(0.9f), flat(0.5f), flat(0.5f)}, {true, false, false}) == flat(0));
  CHECK(run(m, {}, {}) == flat(0));
}

TEST(mixer_ramps) {
  TrackMixer m;
  const std::vector<Sound> t{flat(1.0f), flat(0.5f), flat(0.5f)};
  Sound all = run(m, t, {true, true, true});
  for (const std::vector<bool>& on : {std::vector<bool>{true, true, false}, {true, false, false}, {true, true, true}}) {
    const Sound s = run(m, t, on);
    all.insert(all.end(), s.begin(), s.end());
  }
  for (size_t i = 2; i < all.size(); ++i) CHECK(std::fabs(all[i] - all[i - 2]) <= 1.01f / kTickRamp);
  CHECK(all[kFrames * 4 - 1] == 0.5f && all[kFrames * 6 - 1] == 0.0f && all[kFrames * 8 - 1] == 1.0f);
}

TEST(mixer_single_track) {
  const std::vector<Sound> one{wave(0.5f)}, two{wave(0.5f), wave(0.1f)};
  for (const auto& t : {one, two}) {
    TrackMixer m;
    CHECK(run(m, t, std::vector<bool>(t.size(), true)) == t[0]);
    run(m, t, {false, true});
    CHECK(run(m, t, {false, true}) == flat(0));
  }
}

TEST(frame_step_waits_shows_drops) {
  CHECK(frame_step(1000, 980, 16) == FrameStep::Wait);
  CHECK(frame_step(1000, 999, 16) == FrameStep::Wait);
  for (int late : {0, 8, 16}) CHECK(frame_step(1000, 1000 + late, 16) == FrameStep::Show);
  CHECK(frame_step(1000, 1040, 16) == FrameStep::Drop);
}
