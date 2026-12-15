#include "core/audio_mix.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "core/format.h"
#include "core/settings.h"

namespace javil {

namespace {

// floor(a * b / c) for c > 0, b >= 0, without overflowing a * b.
int64_t mul_div_floor(int64_t a, int64_t b, int64_t c) {
  int64_t q = a / c, r = a % c;
  if (r < 0) {
    q -= 1;
    r += c;
  }
  return q * b + r * b / c;
}

bool same_name(std::wstring_view a, std::wstring_view b) {
  return CompareStringOrdinal(a.data(), int(a.size()), b.data(), int(b.size()), TRUE) == CSTR_EQUAL;
}

}  // namespace

int64_t qpc_to_frames(int64_t qpc_delta, int64_t qpc_freq) { return mul_div_floor(qpc_delta, kMixRate, qpc_freq); }

int64_t qpc_to_100ns(int64_t qpc, int64_t qpc_freq) { return mul_div_floor(qpc, 10'000'000, qpc_freq); }

int64_t frames_to_100ns(int64_t frames) { return mul_div_floor(frames, 10'000'000, kMixRate); }

int16_t pcm16(float v) {
  v = std::clamp(v, -1.0f, 1.0f);
  return int16_t(std::lround(v * 32767.0f));
}

int64_t place_packet(int64_t stamped, int64_t expected, bool discontinuity) {
  if (expected < 0 || discontinuity) return stamped;
  const int64_t off = stamped - expected;
  if (off > kResyncFrames || off < -kResyncFrames) return stamped;  // a jump
  if (off > kSnapFrames) return expected + 1;                       // drift: one frame toward the timestamp
  if (off < -kSnapFrames) return expected - 1;
  return expected;  // jitter
}

AudioMixer::AudioMixer(int sources, int64_t start) : position_(start), queued_(size_t(std::max(sources, 0))) {}

void AudioMixer::push(int src, int64_t start_frame, const float* stereo, size_t frames) {
  std::lock_guard lock(mu_);
  if (src < 0 || size_t(src) >= queued_.size()) return;
  std::vector<float>& q = queued_[size_t(src)];
  const int64_t queued_end = position_ + int64_t(q.size() / 2);
  const int64_t end = start_frame + int64_t(frames);
  const int64_t from = std::max(start_frame, queued_end);  // drops what is late and what overlaps the queue
  if (from >= end) return;
  q.insert(q.end(), size_t(from - queued_end) * 2, 0.0f);  // a gap before this piece is silence
  const float* first = stereo + (from - start_frame) * 2;
  q.insert(q.end(), first, first + (end - from) * 2);
}

size_t AudioMixer::pull(int64_t up_to, std::vector<float>& out) {
  std::lock_guard lock(mu_);
  out.clear();
  if (up_to <= position_) return 0;
  const size_t n = size_t(up_to - position_);
  out.assign(n * 2, 0.0f);
  for (std::vector<float>& q : queued_) {
    const size_t take = std::min(q.size(), n * 2);
    for (size_t i = 0; i < take; ++i) out[i] += q[i];
    q.erase(q.begin(), q.begin() + ptrdiff_t(take));
  }
  for (float& v : out) v = std::clamp(v, -1.0f, 1.0f);
  position_ = up_to;
  return n;
}

int64_t AudioMixer::position() const {
  std::lock_guard lock(mu_);
  return position_;
}

uint32_t audio_open_warning(AudioSource source, int32_t hr) {
  if (hr >= 0) return 0;
  if (source == AudioSource::Mic && hr == int32_t(0x80070005)) return MicBlocked;  // E_ACCESSDENIED: privacy
  return AudioFailed;
}

uint32_t choose_app_pid(const std::vector<ProcessEntry>& procs, std::wstring_view exe,
                        const std::vector<uint32_t>& playing) {
  if (exe.empty()) return 0;
  std::vector<const ProcessEntry*> matches;
  for (const ProcessEntry& p : procs)
    if (same_name(p.exe, exe)) matches.push_back(&p);
  if (matches.empty()) return 0;
  for (const ProcessEntry* p : matches)
    if (std::find(playing.begin(), playing.end(), p->pid) != playing.end()) return p->pid;
  for (const ProcessEntry* p : matches) {
    const bool parent_matches =
        std::any_of(matches.begin(), matches.end(), [&](const ProcessEntry* o) { return o->pid == p->parent; });
    if (!parent_matches) return p->pid;
  }
  return matches.front()->pid;
}

namespace {
// Is `pid` inside the process tree of `root` (a child, grandchild, ...; not the same process)?
bool in_tree(const std::vector<ProcessEntry>& procs, uint32_t pid, uint32_t root) {
  for (int depth = 0; depth < 64; ++depth) {
    auto it = std::find_if(procs.begin(), procs.end(), [&](const ProcessEntry& p) { return p.pid == pid; });
    if (it == procs.end() || it->parent == 0 || it->parent == pid) return false;
    pid = it->parent;
    if (pid == root) return true;
  }
  return false;
}
}  // namespace

AppPlan plan_app_sources(const std::vector<std::wstring>& entries, uint32_t window_pid,
                         const std::vector<ProcessEntry>& procs, const std::vector<uint32_t>& playing,
                         const std::vector<uint32_t>& captured, const std::vector<bool>& done) {
  struct Cand {
    size_t entry;
    uint32_t pid;
  };
  std::vector<Cand> cands;
  for (size_t i = 0; i < entries.size(); ++i) {
    if (i < done.size() && done[i]) continue;
    uint32_t pid = 0;
    if (entries[i] == kRecordedWindowApp) {
      const bool alive = std::any_of(procs.begin(), procs.end(), [&](const ProcessEntry& p) { return p.pid == window_pid; });
      if (window_pid != 0 && alive) pid = window_pid;
    } else {
      pid = choose_app_pid(procs, entries[i], playing);
    }
    if (pid != 0) cands.push_back({i, pid});
  }
  AppPlan plan;
  for (size_t j = 0; j < cands.size(); ++j) {
    const uint32_t pid = cands[j].pid;
    bool covered = false;
    for (uint32_t c : captured)
      if (c == pid || in_tree(procs, pid, c) || in_tree(procs, c, pid)) covered = true;
    for (size_t k = 0; k < cands.size() && !covered; ++k) {
      if (k == j) continue;
      const uint32_t other = cands[k].pid;
      if (other == pid ? k < j : in_tree(procs, pid, other)) covered = true;  // the same process: the first entry opens it
    }
    if (covered)
      plan.covered.push_back(cands[j].entry);
    else
      plan.open.push_back({cands[j].entry, pid});
  }
  return plan;
}

}  // namespace javil
