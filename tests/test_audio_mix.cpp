#include <algorithm>

#include "check.h"
#include "core/audio_mix.h"
#include "core/format.h"

using namespace javil;

TEST(mix_sums_and_clamps) {
  AudioMixer m(2); std::vector<float> a(20, 0.25f), b(20, 0.5f), out;
  m.push(0,0,a.data(),10); m.push(1,0,b.data(),10); m.pull(10,out);
  CHECK_EQ(out.size(), 20u); CHECK(out[0] == 0.75f);
  std::vector<float> c(20, 0.8f); m.push(0,10,c.data(),10); m.push(1,10,c.data(),10); m.pull(20,out); CHECK(out[0] == 1.0f);
}
TEST(mix_gap_is_silence) {
  AudioMixer m(1); std::vector<float> a(20, 0.5f), out; m.push(0,10,a.data(),10); m.pull(20,out);
  CHECK(out[0] == 0.0f && out[19] == 0.0f && out[20] == 0.5f);
}
TEST(mix_late_data_trimmed) {
  AudioMixer m(1); std::vector<float> out; m.pull(10,out);
  std::vector<float> a(20); for (int i=0;i<10;++i) a[2*i]=a[2*i+1]=float(i)/10;
  m.push(0,5,a.data(),10); m.pull(15,out); CHECK(out[0] == 0.5f);
}
TEST(mix_long_recording_positions) {
  AudioMixer m(1, 3'000'000'000LL); std::vector<float> a(8, 0.1f), out;
  m.push(0, 3'000'000'000LL, a.data(), 4); CHECK_EQ(m.pull(3'000'000'004LL, out), 4u);
  CHECK_EQ(qpc_to_frames(10'000'000LL*3600*13, 10'000'000), 48000LL*3600*13);
}

TEST(mix_overlap_with_queued_is_dropped) {
  AudioMixer m(1);
  std::vector<float> a(20, 0.25f), b(20, 0.5f), out;
  m.push(0, 0, a.data(), 10);
  m.push(0, 5, b.data(), 10);  // frames 5..9 overlap the queue and are dropped; 10..14 are kept
  CHECK_EQ(m.pull(15, out), 15u);
  CHECK(out[2 * 9] == 0.25f && out[2 * 10] == 0.5f && out[2 * 14 + 1] == 0.5f);
  CHECK_EQ(m.position(), 15);
}

TEST(mix_pull_nothing_new) {
  AudioMixer m(1, 100);
  std::vector<float> out(6, 1.0f);
  CHECK_EQ(m.pull(100, out), 0u);
  CHECK(out.empty());
  CHECK_EQ(m.pull(50, out), 0u);
  CHECK_EQ(m.position(), 100);
}

TEST(mix_qpc_to_frames_floor) {
  CHECK_EQ(qpc_to_frames(0, 10'000'000), 0);
  CHECK_EQ(qpc_to_frames(10'000'000, 10'000'000), 48000);
  CHECK_EQ(qpc_to_frames(3'579'545, 3'579'545), 48000);  // a non-10 MHz counter
  CHECK_EQ(qpc_to_frames(208, 10'000'000), 0);            // 0.998 frames
  CHECK_EQ(qpc_to_frames(209, 10'000'000), 1);
  CHECK_EQ(qpc_to_frames(-1, 10'000'000), -1);  // before the start: floor, not toward zero
}

TEST(mix_qpc_to_100ns) {
  CHECK_EQ(qpc_to_100ns(10'000'000, 10'000'000), 10'000'000);
  CHECK_EQ(qpc_to_100ns(3'579'545, 3'579'545), 10'000'000);
  // 60 days of uptime on a 24 MHz counter: a plain multiply by 1e7 would overflow.
  const int64_t q = 24'000'000LL * 86400 * 60;
  CHECK_EQ(qpc_to_100ns(q, 24'000'000), 10'000'000LL * 86400 * 60);
}

TEST(mix_frames_to_100ns) {
  CHECK_EQ(frames_to_100ns(0), 0);
  CHECK_EQ(frames_to_100ns(48000), 10'000'000);
  CHECK_EQ(frames_to_100ns(800), 166'666);
  CHECK_EQ(frames_to_100ns(48000LL * 3600 * 13), 10'000'000LL * 3600 * 13);
}

TEST(mix_pcm16_clamps) {
  CHECK_EQ(pcm16(0.0f), 0);
  CHECK_EQ(pcm16(1.0f), 32767);
  CHECK_EQ(pcm16(-1.0f), -32767);
  CHECK_EQ(pcm16(2.5f), 32767);
  CHECK_EQ(pcm16(-7.0f), -32767);
  CHECK_EQ(pcm16(0.5f), 16384);  // 16383.5 rounds away from zero
  CHECK_EQ(pcm16(-0.5f), -16384);
}

TEST(mix_place_packet) {
  // First packet, or after a discontinuity: where its timestamp says.
  CHECK_EQ(place_packet(1000, -1, false), 1000);
  CHECK_EQ(place_packet(1000, 990, true), 1000);
  // Timestamp jitter close to where the previous packet ended: contiguous.
  CHECK_EQ(place_packet(1002, 1000, false), 1000);
  CHECK_EQ(place_packet(998, 1000, false), 1000);
  CHECK_EQ(place_packet(1000 + kSnapFrames, 1000, false), 1000);
  CHECK_EQ(place_packet(1000 - kSnapFrames, 1000, false), 1000);
  // Further off, but not a jump: one frame toward the timestamp (clock drift, corrected inaudibly).
  CHECK_EQ(place_packet(1001 + kSnapFrames, 1000, false), 1001);
  CHECK_EQ(place_packet(999 - kSnapFrames, 1000, false), 999);
  CHECK_EQ(place_packet(1000 + kResyncFrames, 1000, false), 1001);
  CHECK_EQ(place_packet(1000 - kResyncFrames, 1000, false), 999);
  // A jump (loopback resuming after silence, a glitch): resync to the timestamp.
  CHECK_EQ(place_packet(1001 + kResyncFrames, 1000, false), 1001 + kResyncFrames);
  CHECK_EQ(place_packet(999 - kResyncFrames, 1000, false), 999 - kResyncFrames);
  CHECK_EQ(place_packet(1000 + 2880, 1000, false), 1000 + 2880);  // 60 ms
}

TEST(mix_place_packet_drift_converges) {
  // A device clock 200 ppm fast against QPC (more than any real device), 10 ms packets, one hour: never a hard
  // resync, and the placement stays within a couple of frames past the snap window.
  for (const double ppm : {200.0, -200.0}) {
    int64_t expected = -1, hard = 0, worst = 0;
    const int64_t frames = 480;
    for (int64_t k = 0; k < 360'000; ++k) {
      const int64_t stamped = int64_t(double(k * frames) * (1.0 + ppm * 1e-6)) + 7;
      const int64_t at = place_packet(stamped, expected, false);
      if (expected >= 0 && at == stamped && at != expected && (at - expected > 1 || expected - at > 1)) ++hard;
      const int64_t off = stamped - at;
      worst = std::max(worst, off < 0 ? -off : off);
      expected = at + frames;
    }
    CHECK_EQ(hard, 0);
    CHECK(worst <= kSnapFrames + 2);
  }
}

TEST(mix_open_warning) {
  CHECK_EQ(audio_open_warning(AudioSource::Mic, 0), 0u);
  CHECK_EQ(audio_open_warning(AudioSource::Mic, int32_t(0x80070005)), uint32_t(MicBlocked));  // E_ACCESSDENIED
  CHECK_EQ(audio_open_warning(AudioSource::Mic, int32_t(0x80070490)), uint32_t(AudioFailed));  // no device
  CHECK_EQ(audio_open_warning(AudioSource::System, int32_t(0x80070005)), uint32_t(AudioFailed));
  CHECK_EQ(audio_open_warning(AudioSource::App, int32_t(0x88890004)), uint32_t(AudioFailed));  // invalidated
  CHECK_EQ(audio_open_warning(AudioSource::App, 1), 0u);  // S_FALSE is success
}

TEST(mix_choose_app_pid) {
  const std::vector<ProcessEntry> procs = {
      {4, 0, L"System"},       {100, 1, L"explorer.exe"}, {200, 100, L"Chrome.exe"},
      {210, 200, L"chrome.exe"}, {220, 200, L"chrome.exe"}, {300, 100, L"spotify.exe"},
  };
  CHECK_EQ(choose_app_pid(procs, L"nosuchapp.exe", {}), 0u);
  CHECK_EQ(choose_app_pid(procs, L"SPOTIFY.EXE", {}), 300u);  // case-insensitive
  CHECK_EQ(choose_app_pid(procs, L"chrome.exe", {220}), 220u);  // the one playing sound
  CHECK_EQ(choose_app_pid(procs, L"chrome.exe", {999}), 200u);  // else the root of the tree
  CHECK_EQ(choose_app_pid(procs, L"chrome.exe", {}), 200u);
  // A tree whose root exited: the first match.
  const std::vector<ProcessEntry> orphans = {{210, 200, L"chrome.exe"}, {220, 210, L"chrome.exe"}};
  CHECK_EQ(choose_app_pid(orphans, L"chrome.exe", {}), 210u);
  CHECK_EQ(choose_app_pid(procs, L"", {}), 0u);
}

TEST(saved_body_audio_failed) {
  SavedInfo i{L"a.mp4", 1000, 2048, AudioFailed | AppNotRunning, 1920, 1080, 60};
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 2 KB\n"
                         L"Chosen programs were not running. Recorded without their sound.\n"
                         L"Sound could not be recorded. Saved without it.");
}

// A source that joins late: silence before its first frame, its sound where its timestamps put it, and the sources
// already running are not disturbed.
TEST(mix_source_joining_late) {
  AudioMixer m(3);
  std::vector<float> a(2 * 480, 0.25f), b(2 * 100, 0.5f), out;
  m.push(0, 0, a.data(), 480);
  CHECK_EQ(m.pull(300, out), 300u);  // the timeline has moved on before source 1 shows up
  CHECK(out[0] == 0.25f);
  m.push(0, 480, a.data(), 480);
  m.push(1, 400, b.data(), 100);  // late: its first frame lands at 400, inside what is still to be pulled
  CHECK_EQ(m.pull(960, out), 660u);
  CHECK(out[0] == 0.25f);                // frame 300: source 0 alone (index 0 of this pull)
  CHECK(out[2 * (399 - 300)] == 0.25f);  // frame 399: still source 0 alone
  CHECK(out[2 * (400 - 300)] == 0.75f);  // frame 400: both
  CHECK(out[2 * (499 - 300)] == 0.75f);
  CHECK(out[2 * (500 - 300)] == 0.25f);  // frame 500: source 1 ended
  // Frames a late source stamps before the position are dropped, not shifted.
  m.push(2, 900, b.data(), 100);
  CHECK_EQ(m.pull(1000, out), 40u);
  CHECK(out[0] == 0.5f && out[2 * 39] == 0.5f);  // only frames 960-999 of its 900-999 were still wanted
}

namespace {
std::vector<ProcessEntry> tree() {
  return {{100, 1, L"game.exe"},  {101, 100, L"game.exe"}, {102, 101, L"helper.exe"},
          {200, 1, L"spotify.exe"}, {300, 1, L"vlc.exe"},  {400, 1, L"chrome.exe"}, {401, 400, L"chrome.exe"}};
}
}  // namespace

TEST(plan_app_sources_resolves_each_entry) {
  const auto p = plan_app_sources({L"*", L"spotify.exe", L"vlc.exe"}, 100, tree(), {}, {}, {false, false, false});
  CHECK_EQ(p.open.size(), 3u);
  CHECK(p.open[0].entry == 0 && p.open[0].pid == 100u);  // the recorded window's app: the target pid
  CHECK(p.open[1].entry == 1 && p.open[1].pid == 200u);
  CHECK(p.open[2].entry == 2 && p.open[2].pid == 300u);
  CHECK(p.covered.empty());
}

TEST(plan_app_sources_not_running_stays_pending) {
  const auto p = plan_app_sources({L"nope.exe", L"*"}, 0, tree(), {}, {}, {false, false});
  CHECK(p.open.empty() && p.covered.empty());  // neither is running: both are tried again later
  const auto q = plan_app_sources({L"*"}, 4242, tree(), {}, {}, {false});  // a window pid that is not a process
  CHECK(q.open.empty());
}

TEST(plan_app_sources_dedupes_same_pid_and_trees) {
  // The window's app is the game, and the user also ticked game.exe: one source.
  auto p = plan_app_sources({L"*", L"game.exe"}, 100, tree(), {}, {}, {false, false});
  CHECK_EQ(p.open.size(), 1u);
  CHECK(p.open[0].pid == 100u);
  CHECK((p.covered == std::vector<size_t>{1}));
  // helper.exe (pid 102) lives in the game's process tree, which process loopback records whole.
  p = plan_app_sources({L"helper.exe", L"game.exe"}, 0, tree(), {}, {}, {false, false});
  CHECK_EQ(p.open.size(), 1u);
  CHECK(p.open[0].entry == 1 && p.open[0].pid == 100u);
  CHECK((p.covered == std::vector<size_t>{0}));
  // chrome.exe: the root of its tree is chosen (401's parent is a match).
  p = plan_app_sources({L"chrome.exe"}, 0, tree(), {}, {}, {false});
  CHECK(p.open.size() == 1 && p.open[0].pid == 400u);
}

TEST(plan_app_sources_late_starters) {
  // At the start only spotify was running.
  std::vector<ProcessEntry> procs{{200, 1, L"spotify.exe"}};
  std::vector<bool> done{false, false};
  auto p = plan_app_sources({L"spotify.exe", L"vlc.exe"}, 0, procs, {}, {}, done);
  CHECK(p.open.size() == 1 && p.open[0].entry == 0);
  done[0] = true;
  std::vector<uint32_t> captured{200};
  // Later vlc starts; spotify is done and not asked again.
  procs.push_back({300, 1, L"vlc.exe"});
  p = plan_app_sources({L"spotify.exe", L"vlc.exe"}, 0, procs, {}, captured, done);
  CHECK(p.open.size() == 1 && p.open[0].entry == 1 && p.open[0].pid == 300u);
  CHECK(p.covered.empty());
  done[1] = true;
  captured.push_back(300);
  p = plan_app_sources({L"spotify.exe", L"vlc.exe"}, 0, procs, {}, captured, done);
  CHECK(p.open.empty() && p.covered.empty());  // nothing left to poll for
}

TEST(plan_app_sources_late_child_of_captured_tree) {
  // game is captured (pid 100); a program that turns out to be inside its tree is covered, not recorded twice.
  std::vector<uint32_t> captured{100};
  auto p = plan_app_sources({L"game.exe", L"helper.exe"}, 0, tree(), {}, captured, {true, false});
  CHECK(p.open.empty());
  CHECK((p.covered == std::vector<size_t>{1}));
  // A new program that is the PARENT of a captured one would record it twice: skipped too.
  p = plan_app_sources({L"helper.exe", L"game.exe"}, 0, tree(), {}, {102}, {true, false});
  CHECK(p.open.empty());
  CHECK((p.covered == std::vector<size_t>{1}));
}
