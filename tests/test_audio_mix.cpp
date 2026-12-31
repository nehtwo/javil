#include <algorithm>
#include <cmath>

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
// game.exe 100 -> 101 -> helper.exe 102, and 103 (another helper.exe-named child of 100); chrome 400 -> 401.
// Creation times grow with the pid here, so a parent is always older than its child.
std::vector<ProcessEntry> tree() {
  return {{100, 1, L"game.exe", 10},    {101, 100, L"game.exe", 11},     {102, 101, L"helper.exe", 12},
          {103, 100, L"sidekick.exe", 13}, {200, 1, L"spotify.exe", 20}, {300, 1, L"vlc.exe", 30},
          {400, 1, L"chrome.exe", 40},  {401, 400, L"chrome.exe", 41}};
}
std::vector<uint32_t> pids(const AppPlan& p) {
  std::vector<uint32_t> v;
  for (const AppPick& k : p.open) v.push_back(k.pid);
  return v;
}
using Pids = std::vector<uint32_t>;
}  // namespace

TEST(plan_app_sources_resolves_each_entry) {
  const auto p = plan_app_sources({L"*", L"spotify.exe", L"vlc.exe"}, 100, tree(), {}, {}, {});
  CHECK((pids(p) == Pids{100, 200, 300}));
  CHECK(p.open[1].entry == 1 && p.found && p.retire.empty());
}

TEST(plan_app_sources_not_running_opens_nothing) {
  auto p = plan_app_sources({L"nope.exe"}, 0, tree(), {}, {}, {});
  CHECK(p.open.empty() && !p.found);
  p = plan_app_sources({L"*"}, 0, tree(), {}, {}, {});  // no window process: never resolves
  CHECK(p.open.empty() && !p.found);
  std::vector<ProcessEntry> with_idle = tree();
  with_idle.push_back({0, 0, L"System Idle Process", 1});
  p = plan_app_sources({L"nope.exe", L"*"}, 0, with_idle, {}, {}, {});  // a miss is not the idle process (pid 0)
  CHECK(p.open.empty() && !p.found);
  p = plan_app_sources({L"*"}, 4242, tree(), {}, {}, {});  // the window's process is gone
  CHECK(p.open.empty() && !p.found);
}

TEST(plan_app_sources_one_source_per_tree) {
  // The window's app is the game and game.exe is ticked too; helper.exe and sidekick.exe live in its tree.
  auto p = plan_app_sources({L"helper.exe", L"*", L"game.exe", L"sidekick.exe"}, 100, tree(), {}, {}, {});
  CHECK((pids(p) == Pids{100}));
  p = plan_app_sources({L"chrome.exe"}, 0, tree(), {}, {}, {});  // the root of the tree is chosen
  CHECK((pids(p) == Pids{400}));
}

TEST(plan_app_sources_same_result_whenever_programs_are_found) {
  const std::vector<std::wstring> e{L"helper.exe", L"game.exe", L"sidekick.exe"};
  // All found at the start: the game's tree is recorded once, whole.
  CHECK((pids(plan_app_sources(e, 0, tree(), {}, {}, {})) == Pids{100}));
  // The helper was found first and its source runs; then the game starts. The parent is opened, and the helper's
  // source is stopped only once the parent's source records.
  const auto step1 = plan_app_sources(e, 0, tree(), {}, {{102, 12, true}}, {});
  CHECK((pids(step1) == Pids{100}));
  CHECK(step1.retire.empty());
  const auto opening = plan_app_sources(e, 0, tree(), {}, {{102, 12, true}, {100, 10, false}}, {});
  CHECK(opening.open.empty() && opening.retire.empty());  // the parent is not recording yet: nothing is lost
  const auto step2 = plan_app_sources(e, 0, tree(), {}, {{102, 12, true}, {100, 10, true}}, {});
  CHECK(step2.open.empty());
  CHECK((step2.retire == Pids{102}));
  // The game was found first: the helper and the sidekick add nothing.
  const auto other = plan_app_sources(e, 0, tree(), {}, {{100, 10, true}}, {});
  CHECK(other.open.empty() && other.retire.empty());
}

TEST(plan_app_sources_stale_parent_pid_is_no_ancestor) {
  // spotify got pid 50, the pid of the launcher that started the game and exited; the game still names 50 as its
  // parent but spotify is newer than the game.
  std::vector<ProcessEntry> procs{{100, 50, L"game.exe", 10}, {50, 1, L"spotify.exe", 99}};
  const auto p = plan_app_sources({L"game.exe", L"spotify.exe"}, 0, procs, {}, {{100, 10, true}}, {});
  CHECK((pids(p) == Pids{50}));
  CHECK(p.retire.empty());
  // The same when both are looked for at once.
  CHECK((pids(plan_app_sources({L"game.exe", L"spotify.exe"}, 0, procs, {}, {}, {})) == Pids{100, 50}));
  // A child whose parent time is unknown is not taken for a child.
  std::vector<ProcessEntry> unknown{{100, 1, L"a.exe", 0}, {101, 100, L"b.exe", 0}};
  CHECK((pids(plan_app_sources({L"a.exe", L"b.exe"}, 0, unknown, {}, {}, {})) == Pids{100, 101}));
}

TEST(plan_app_sources_failed_parent_lets_children_record) {
  // The game's source failed to open: it counts as covering nothing, so the helper is recorded on its own.
  const auto p = plan_app_sources({L"game.exe", L"helper.exe"}, 0, tree(), {}, {}, {{100, 10, false}});
  CHECK((pids(p) == Pids{102}));
  // And an ended source is not opened again, while a restarted program (new creation time) is.
  CHECK(plan_app_sources({L"vlc.exe"}, 0, tree(), {}, {}, {{300, 30, false}}).open.empty());
  CHECK((pids(plan_app_sources({L"vlc.exe"}, 0, tree(), {}, {}, {{300, 29, false}})) == Pids{300}));
}

TEST(plan_app_sources_empty_snapshot_changes_nothing) {
  // A failed process snapshot is empty: live sources must not look gone, and nothing is opened.
  const auto p = plan_app_sources({L"spotify.exe", L"*"}, 100, {}, {}, {{200, 20, true}}, {});
  CHECK(p.open.empty() && p.retire.empty() && !p.found);
}

TEST(plan_app_sources_program_that_exits_and_returns) {
  // spotify (pid 200) ran and exited; its source is retired. Started again as pid 210.
  std::vector<ProcessEntry> procs{{210, 1, L"spotify.exe", 70}};
  const auto p = plan_app_sources({L"spotify.exe"}, 0, procs, {}, {{200, 20, true}}, {});
  CHECK((pids(p) == Pids{210}));
  CHECK((p.retire == Pids{200}));
  // Same pid reused by another instance counts as gone too.
  const auto q = plan_app_sources({L"spotify.exe"}, 0, procs, {}, {{210, 5, true}}, {});
  CHECK((q.retire == Pids{210}));
}

TEST(stem_slots_layout) {
  CHECK(stem_slots(false, true, false, true, 2, false).empty());
  CHECK(stem_slots(true, true, false, false, 0, false).empty());          // one source: mix only
  CHECK((stem_slots(true, true, false, true, 2, false) == std::vector<int>{kMicSlot, kAppSlot0, kAppSlot0 + 1}));
  CHECK((stem_slots(true, true, true, false, 0, false) == std::vector<int>{kMicSlot, kSystemSlot}));
  CHECK((stem_slots(true, false, false, true, 2, false) == std::vector<int>{kAppSlot0, kAppSlot0 + 1}));
  CHECK_EQ(stem_slots(true, false, false, true, 20, false).size(), 8u);
}
TEST(stem_slots_groups) {
  using V = std::vector<int>;
  CHECK((stem_slots(true, true, true, false, 0, true) == V{kMicSlot, 100, 101, 102, 103}));
  CHECK((stem_slots(true, false, true, false, 0, true) == V{100, 101, 102, 103}));
  CHECK(stem_slots(false, true, true, false, 0, true).empty());
}
TEST(mix_slot_out_of_mix) {
  AudioMixer m(kAudioSlots);
  const std::vector<float> a(20, 0.25f), b(20, 0.5f);
  std::vector<float> out;
  std::vector<std::vector<float>> st;
  m.set_stem_key(kGroupSlot0, kGroupKey0);
  m.set_in_mix(kGroupSlot0, false);
  m.push(kSystemSlot, 0, a.data(), 10);
  m.push(kGroupSlot0, 0, b.data(), 10);
  CHECK_EQ(m.pull(10, out, {kGroupKey0}, st), size_t(10));
  CHECK(out[0] == 0.25f);
  CHECK(st.size() == 1 && st[0].size() == 20 && st[0][0] == 0.5f);
  m.push(kGroupSlot0, 10, b.data(), 10);
  CHECK_EQ(m.pull(20, out), size_t(10));
  CHECK(out[0] == 0.0f);  // without stems too
  m.set_in_mix(kGroupSlot0, true);
  m.push(kGroupSlot0, 20, b.data(), 10);
  m.pull(30, out);
  CHECK(out[0] == 0.5f);
}
TEST(mix_slot_empty_after_pull) {
  AudioMixer m(kAudioSlots);
  const std::vector<float> a(20, 0.25f);
  std::vector<float> out;
  CHECK(m.slot_empty(kGroupSlot0));
  m.push(kGroupSlot0, 0, a.data(), 10);
  CHECK(!m.slot_empty(kGroupSlot0));
  CHECK(m.slot_empty(kGroupSlot0 + 1));
  m.pull(5, out);
  CHECK(!m.slot_empty(kGroupSlot0));  // half of it still waits
  m.pull(10, out);
  CHECK(m.slot_empty(kGroupSlot0));
}
TEST(mix_pull_with_stems) {
  AudioMixer m(kAudioSlots); std::vector<float> a(20, 0.25f), b(20, 0.5f), out; std::vector<std::vector<float>> st;
  m.push(kMicSlot, 0, a.data(), 10); m.push(kAppSlot0 + 1, 2, b.data(), 8);
  CHECK_EQ(m.pull(10, out, {kMicSlot, kAppSlot0, kAppSlot0 + 1}, st), 10u);
  CHECK_EQ(st.size(), 3u); CHECK_EQ(st[1].size(), 20u);
  CHECK(out[0] == 0.25f && out[4] == 0.75f);
  CHECK(st[0][0] == 0.25f && st[1][4] == 0.0f && st[2][0] == 0.0f && st[2][4] == 0.5f);
}

TEST(mix_stem_sums_slots_with_one_key) {
  // Two instances of one program: two free slots, both tagged with entry 0's key; they sum into one stem.
  AudioMixer m(kAudioSlots); std::vector<float> a(20, 0.25f), b(20, 0.5f), c(20, 0.75f), out; std::vector<std::vector<float>> st;
  m.set_stem_key(kAppSlot0 + 3, kAppSlot0);
  m.set_stem_key(kAppSlot0 + 4, kAppSlot0);
  m.push(kAppSlot0 + 3, 0, a.data(), 10); m.push(kAppSlot0 + 4, 0, b.data(), 10); m.push(kMicSlot, 0, c.data(), 10);
  CHECK_EQ(m.pull(10, out, {kMicSlot, kAppSlot0}, st), 10u);
  CHECK(st[0][0] == 0.75f);
  CHECK(st[1][0] == 0.75f && st[1][19] == 0.75f);  // 0.25 + 0.5
  CHECK(out[0] == 1.0f);                           // the mix is clamped
  // The sum is clamped like the mix.
  m.push(kAppSlot0 + 3, 10, c.data(), 10); m.push(kAppSlot0 + 4, 10, c.data(), 10);
  CHECK_EQ(m.pull(20, out, {kAppSlot0}, st), 10u);
  CHECK(st[0][0] == 1.0f);
}
TEST(mix_stem_without_live_slot_is_silence) {
  AudioMixer m(kAudioSlots); std::vector<float> a(20, 0.25f), out; std::vector<std::vector<float>> st;
  m.set_stem_key(kAppSlot0 + 2, kAppSlot0 + 1);  // a slot tagged for entry 1; entry 0 has nothing
  m.push(kAppSlot0 + 2, 0, a.data(), 10);
  CHECK_EQ(m.pull(10, out, {kAppSlot0, kAppSlot0 + 1}, st), 10u);
  CHECK_EQ(st[0].size(), 20u);
  CHECK(st[0][0] == 0.0f && st[0][19] == 0.0f);
  CHECK(st[1][0] == 0.25f);
}

TEST(mix_program_activation) {
  // The game phase records the game's tree, whatever the session leaves out.
  ProgramActivation a = program_activation(4242, 77);
  CHECK(a.kind == ProgramLoopback::Include);
  CHECK_EQ(a.pid, 4242u);
  a = program_activation(4242, 0);
  CHECK(a.kind == ProgramLoopback::Include);
  CHECK_EQ(a.pid, 4242u);
  // Otherwise the session's own: every program but the tray's tree, or the whole endpoint.
  a = program_activation(0, 77);
  CHECK(a.kind == ProgramLoopback::Exclude);
  CHECK_EQ(a.pid, 77u);
  a = program_activation(0, 0);
  CHECK(a.kind == ProgramLoopback::Endpoint);
  CHECK_EQ(a.pid, 0u);
}

namespace {

// The mix (left) of `total` frames: system sound of 0.5 but for `quiet`, one group program of 0.25 over `group`,
// pulled in pieces of `piece` frames. `stem` gets the program's own track.
struct Span {
  int64_t from, to;
};
std::vector<float> mix_with_hole(int64_t total, Span quiet, Span group, int64_t piece, std::vector<float>* stem = nullptr,
                                 bool in_mix = false) {
  AudioMixer m(kAudioSlots);
  m.set_in_mix(kGroupSlot0, in_mix);
  std::vector<float> sys(size_t(total) * 2, 0.5f), prog(size_t(group.to - group.from) * 2, 0.25f), left, out;
  std::fill(sys.begin() + ptrdiff_t(quiet.from * 2), sys.begin() + ptrdiff_t(quiet.to * 2), 0.0f);
  m.push(kSystemSlot, 0, sys.data(), size_t(total));
  m.push(kGroupSlot0, group.from, prog.data(), size_t(group.to - group.from));
  std::vector<std::vector<float>> st;
  for (int64_t at = 0; at < total; at = m.position()) {
    m.pull(std::min(at + piece, total), out, {kGroupSlot0}, st);
    for (size_t i = 0; i < out.size(); i += 2) {
      left.push_back(out[i]);
      if (stem) stem->push_back(st[0][i]);
    }
  }
  return left;
}

}  // namespace

// Windows' capture of all programs goes silent for 31 ms when a program starts or stops playing.
TEST(mix_hole_filled_from_groups) {
  std::vector<float> stem;
  const std::vector<float> left = mix_with_hole(9600, {4000, 5508}, {0, 9600}, 9600, &stem);
  CHECK(left[4000] == 0.25f && left[4700] == 0.25f && left[5507] == 0.25f);
  CHECK(left[3000] == 0.5f && left[6500] == 0.5f);
  CHECK(std::all_of(stem.begin(), stem.end(), [](float v) { return v == 0.25f; }));  // the track itself is as it was
}
TEST(mix_hole_joins_fade) {
  const std::vector<float> left = mix_with_hole(9600, {4000, 5508}, {0, 9600}, 9600);
  float step = 0.0f;
  for (size_t i = 1; i < left.size(); ++i) step = std::max(step, std::abs(left[i] - left[i - 1]));
  CHECK(step > 0.0f && step < 0.01f);  // never the whole 0.25 at once
}
TEST(mix_hole_same_in_any_pieces) {
  const std::vector<float> whole = mix_with_hole(9600, {4000, 5508}, {0, 9600}, 9600);
  CHECK(whole[4700] == 0.25f);
  for (const int64_t piece : {1, 480, 800, 1003}) CHECK(mix_with_hole(9600, {4000, 5508}, {0, 9600}, piece) == whole);
}
TEST(mix_silence_that_is_no_hole_stays) {
  auto quiet_at = [](Span quiet, Span group, int64_t at) {
    return mix_with_hole(9600, quiet, group, 480)[size_t(at)] == 0.0f;
  };
  CHECK(quiet_at({0, 1508}, {0, 9600}, 700));        // before the first sound: the program's capture may run ahead
  CHECK(quiet_at({8092, 9600}, {0, 9600}, 9000));    // after the last: it may run behind
  CHECK(quiet_at({3000, 7000}, {0, 9600}, 5000));    // too long
  CHECK(quiet_at({4000, 4300}, {0, 9600}, 4100));    // too short
  CHECK(quiet_at({4000, 5508}, {0, 4480}, 4200));    // the program is silent too, 10 ms behind
  CHECK(quiet_at({4000, 5508}, {5028, 9600}, 5200)); // and 10 ms ahead
}
TEST(mix_hole_needs_group_sound) {
  // Sources that are in the mix are added to it anyway, and fill nothing.
  const std::vector<float> left = mix_with_hole(9600, {4000, 5508}, {0, 9600}, 480, nullptr, true);
  CHECK(left[3000] == 0.75f && left[3999] == 0.75f && left[4000] == 0.25f && left[5508] == 0.75f);
}
