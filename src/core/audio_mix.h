#pragma once
// Pure logic of the recording's audio: the shared timeline, the mixer, and the small decisions around
// capture sources. No WASAPI, no Media Foundation.
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace javil {

// Every source is converted to this rate, stereo, and mixed into one track.
constexpr int kMixRate = 48000;

// Frames at kMixRate in `qpc_delta` counter units (rounded down, also for negative deltas). No overflow for any
// realistic recording length.
int64_t qpc_to_frames(int64_t qpc_delta, int64_t qpc_freq);
// A QueryPerformanceCounter value in 100 ns units (WASAPI packet timestamps use those), without overflow.
int64_t qpc_to_100ns(int64_t qpc, int64_t qpc_freq);
// Media Foundation time (100 ns units) of frame `frames` at kMixRate.
int64_t frames_to_100ns(int64_t frames);
// One float sample as 16-bit PCM: clamped to [-1, 1], scaled by 32767, rounded.
int16_t pcm16(float v);

// Packets whose timestamp is within this many frames of where the source's previous packet ended are placed right
// after it, so timestamp jitter never adds clicks (tiny gaps or dropped frames).
constexpr int64_t kSnapFrames = kMixRate / 1000;  // 1 ms
// Beyond kSnapFrames and up to this many, the placement moves one frame per packet toward the timestamp, so a device
// clock that drifts against QPC is followed inaudibly. Further off is a jump: the packet goes where its timestamp says.
constexpr int64_t kResyncFrames = kMixRate / 20;  // 50 ms
// Where a packet goes on the timeline, given `stamped` (its timestamp in frames) and `expected` (the end of the
// previous packet, -1 for none): see kSnapFrames and kResyncFrames. A discontinuity always goes to `stamped`.
int64_t place_packet(int64_t stamped, int64_t expected, bool discontinuity);

// The sound groups (core/sound_groups.h): how many, and how many programs are captured for them at once.
inline constexpr int kSoundGroups = 4, kMaxGroupSources = 16;
// Mixer slots: the microphone, all system sound, one for each APPLICATION SOUND entry (up to 8, Settings'
// kMaxAppExes), then one for each program captured for a sound group (in its group's track, not in the mix).
enum AudioSlot : int {
  kMicSlot,
  kSystemSlot,
  kAppSlot0,
  kGroupSlot0 = kAppSlot0 + 8,
  kAudioSlots = kGroupSlot0 + kMaxGroupSources
};
// The stem key of sound group g is kGroupKey0 + g; no slot has such a number.
inline constexpr int kGroupKey0 = 100;
static_assert(kGroupKey0 >= kAudioSlots);
// The stem key of each audio track after the mix, in file order (Mic, System, then the app entries). A key is the
// slot a source normally has (kMicSlot, kSystemSlot, kAppSlot0 + entry); program sources take any free app slot and
// are tagged with their entry's key (set_stem_key), so a stem sums every slot tagged with its key. Empty when
// `separate` is off or fewer than two tracks would result. `app_entries` is capped at 8. With `groups`, instead Mic
// (when on) and every sound group: the system sound is the mix's then, and has no track of its own.
std::vector<int> stem_slots(bool separate, bool mic, bool system, bool app, size_t app_entries, bool groups);

// The names of a file's `tracks` sound tracks, in file order: "Mix", then one per stem ("Mic", "System", "Recorded
// window" or the entry's exe name, or a group's "Game", "Discord", "Browser", "Other"). Just "Mix" when the file has
// one track; empty when it has none, or a number that does not fit the stems.
std::vector<std::wstring> sound_track_names(const std::vector<int>& stems,
                                            const std::vector<std::wstring>& app_entries, size_t tracks);

// Windows' capture of all programs goes silent for 31.4 ms whenever a program starts or stops playing; the capture of
// a single program does not. The mix takes such a hole of kSystemSlot from the sources that are not in the mix (the
// sound groups'). Silence is a hole only if it is this long, has system sound on both sides, and those sources play
// during most of it: they run up to about 20 ms ahead or behind, so they alone do not tell a hole from a pause.
constexpr int64_t kMinHoleFrames = kMixRate * 15 / 1000;
constexpr int64_t kMaxHoleFrames = kMixRate * 60 / 1000;
// The mix fades over to them, and back, in this many frames on each side of the hole.
constexpr int64_t kHoleFadeFrames = kMixRate * 3 / 1000;

// Mixes several sources, each pushed in its own pieces at their timeline positions, into one interleaved stereo float
// stream at kMixRate. Thread-safe: capture threads push while the encoder side pulls.
class AudioMixer {
 public:
  explicit AudioMixer(int sources, int64_t start = 0);
  // Queues `frames` interleaved stereo frames of source `src` starting at timeline frame `start_frame`. Frames before
  // position() are dropped, and so are frames that overlap data already queued for that source.
  void push(int src, int64_t start_frame, const float* stereo, size_t frames);
  // Replaces `out` with the mixed frames [position(), up_to) and returns their count (0 when up_to <= position()).
  // Missing data is silence; the sum is clamped to [-1, 1].
  size_t pull(int64_t up_to, std::vector<float>& out);
  // As above, and `stem_out[k]` gets the sum of the slots tagged with key `stems[k]` for the same span (silence
  // where there is none, clamped), each the size of `out`.
  size_t pull(int64_t up_to, std::vector<float>& out, const std::vector<int>& stems,
              std::vector<std::vector<float>>& stem_out);
  int64_t position() const;
  // Tags `slot` with stem key `key` (default: the slot's own number). Frames queued before the call are tagged too.
  void set_stem_key(int slot, int key);
  // Whether `slot` is added to the mix (the default), or only to the stem of its key.
  void set_in_mix(int slot, bool on);
  // Nothing of `slot` is waiting to be pulled: a new source may take it without its key or mix setting reaching the
  // last one's sound.
  bool slot_empty(int slot) const;

 private:
  void fill_holes(int64_t frames);  // under mu_: the holes of the system sound that reach the next `frames` frames
  mutable std::mutex mu_;
  int64_t position_;
  std::vector<int> keys_;                   // per source: its stem key
  std::vector<bool> in_mix_;                // per source: added to the mix
  std::vector<std::vector<float>> queued_;  // per source: interleaved frames from position_ on
};

// Capture sources, and the warning a failure to open one gives (0 on success).
enum class AudioSource { Mic, System, App };
uint32_t audio_open_warning(AudioSource source, int32_t hr);

// What the SYSTEM slot records. `include_pid` non-zero (an AUTO replay's game phase): that process tree only, and
// nothing when that cannot be opened. Otherwise every program but the tree `exclude_pid`, or, with no pid to leave
// out (or where that cannot be opened), the default playback endpoint's loopback.
enum class ProgramLoopback { Include, Exclude, Endpoint };
struct ProgramActivation {
  ProgramLoopback kind;
  uint32_t pid;  // the tree recorded (Include) or left out (Exclude); 0 for Endpoint
};
ProgramActivation program_activation(uint32_t include_pid, uint32_t exclude_pid);

// A running process, for matching Settings::app_exes.
struct ProcessEntry {
  uint32_t pid;
  uint32_t parent;
  std::wstring exe;  // file name, as the snapshot reports it
  uint64_t created = 0;  // creation time (FILETIME ticks); 0 when it could not be read
};
// The process to record for `exe` (a file name, matched case-insensitively): one in `playing` (pids with an active
// audio session), else one whose parent is not also a match (the root of an app's process tree, which process
// loopback records whole), else the first match. 0 when nothing matches.
uint32_t choose_app_pid(const std::vector<ProcessEntry>& procs, std::wstring_view exe,
                        const std::vector<uint32_t>& playing);

// APPLICATION SOUND with several programs. Process loopback records a pid and its whole process tree, so two
// sources inside one tree would play it twice; the plan keeps one source per tree, the topmost chosen process.
// A process counts as a child only when its parent is running and was created earlier (parent pids are not cleared
// when a parent exits and can be reused).
struct LiveSource {  // a source that is open or opening for `pid`
  uint32_t pid;
  uint64_t created = 0;
  bool ready = false;  // it opened and records
};
const ProcessEntry* find_process(const std::vector<ProcessEntry>& procs, uint32_t pid);  // nullptr: not running
// Is `pid` below `root` in the process tree (a child, grandchild, ...; not the same process)? A parent counts only if
// it runs and was created before its child; when either time is unknown, only with `unknown_times`.
bool in_process_tree(const std::vector<ProcessEntry>& procs, uint32_t pid, uint32_t root, bool unknown_times = false);
// The source records this very process (not an older one that had its pid). Unknown times match.
bool same_instance(const LiveSource& s, const ProcessEntry& p);
struct AppPick {
  size_t entry;  // the first entry that resolved to this process
  uint32_t pid;
};
struct AppPlan {
  std::vector<AppPick> open;     // processes to give a source
  std::vector<uint32_t> retire;  // pids of live sources to stop: gone, or recorded by a ready source of a parent
  bool found = false;            // some entry resolved to a running process
};
// `entries` is Settings::app_exes (kRecordedWindowApp stands for `window_pid`). `live` are the sources now running,
// `tried` the process instances whose source ended or failed and must not be opened again. The plan is a function of
// what runs now, so the same programs give the same sources whether they were found at the start or later.
AppPlan plan_app_sources(const std::vector<std::wstring>& entries, uint32_t window_pid,
                         const std::vector<ProcessEntry>& procs, const std::vector<uint32_t>& playing,
                         const std::vector<LiveSource>& live, const std::vector<LiveSource>& tried);

}  // namespace javil
