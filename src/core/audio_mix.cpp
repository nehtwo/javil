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

AudioMixer::AudioMixer(int sources, int64_t start) : position_(start), queued_(size_t(std::max(sources, 0))) {
  for (size_t i = 0; i < queued_.size(); ++i) keys_.push_back(int(i));
  in_mix_.assign(queued_.size(), true);
}

void AudioMixer::set_stem_key(int slot, int key) {
  std::lock_guard lock(mu_);
  if (slot >= 0 && size_t(slot) < keys_.size()) keys_[size_t(slot)] = key;
}

void AudioMixer::set_in_mix(int slot, bool on) {
  std::lock_guard lock(mu_);
  if (slot >= 0 && size_t(slot) < in_mix_.size()) in_mix_[size_t(slot)] = on;
}

bool AudioMixer::slot_empty(int slot) const {
  std::lock_guard lock(mu_);
  return slot < 0 || size_t(slot) >= queued_.size() || queued_[size_t(slot)].empty();
}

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

std::vector<int> stem_slots(bool separate, bool mic, bool system, bool app, size_t app_entries, bool groups) {
  std::vector<int> slots;
  if (!separate) return slots;
  if (mic) slots.push_back(kMicSlot);
  if (groups) {
    for (int g = 0; g < kSoundGroups; ++g) slots.push_back(kGroupKey0 + g);
    return slots;
  }
  if (system) slots.push_back(kSystemSlot);
  if (app)
    for (size_t i = 0; i < std::min<size_t>(app_entries, kGroupSlot0 - kAppSlot0); ++i) slots.push_back(kAppSlot0 + int(i));
  if (slots.size() < 2) slots.clear();
  return slots;
}

size_t AudioMixer::pull(int64_t up_to, std::vector<float>& out) {
  std::vector<std::vector<float>> none;
  return pull(up_to, out, {}, none);
}

std::vector<std::wstring> sound_track_names(const std::vector<int>& stems,
                                            const std::vector<std::wstring>& app_entries, size_t tracks) {
  constexpr const wchar_t* kGroupNames[kSoundGroups] = {L"Game", L"Discord", L"Browser", L"Other"};
  if (tracks == 1) return {L"Mix"};
  if (tracks != stems.size() + 1 || tracks == 0) return {};
  std::vector<std::wstring> names{L"Mix"};
  for (const int key : stems) {
    const size_t entry = size_t(key - kAppSlot0);
    if (key == kMicSlot) names.push_back(L"Mic");
    else if (key == kSystemSlot) names.push_back(L"System");
    else if (key >= kGroupKey0 && key < kGroupKey0 + kSoundGroups) names.push_back(kGroupNames[key - kGroupKey0]);
    else if (entry >= app_entries.size()) return {};
    else names.push_back(app_entries[entry] == kRecordedWindowApp ? L"Recorded window" : app_entries[entry]);
  }
  return names;
}

void AudioMixer::fill_holes(int64_t frames) {
  if (queued_.size() <= size_t(kSystemSlot)) return;
  std::vector<const std::vector<float>*> apart;  // the sources that are not in the mix
  for (size_t src = 0; src < queued_.size(); ++src)
    if (!in_mix_[src] && !queued_[src].empty()) apart.push_back(&queued_[src]);
  if (apart.empty()) return;
  std::vector<float>& sys = queued_[size_t(kSystemSlot)];
  const int64_t end = int64_t(sys.size() / 2);
  auto quiet = [&](int64_t i) { return sys[size_t(i) * 2] == 0.0f && sys[size_t(i) * 2 + 1] == 0.0f; };
  auto sum = [&](size_t sample) {
    float v = 0.0f;
    for (const std::vector<float>* q : apart)
      if (sample < q->size()) v += (*q)[sample];
    return v;
  };
  // A hole is filled at the last moment, when its first fade is about to be pulled: the sources have come furthest then.
  for (int64_t from = 1; from < end && from - kHoleFadeFrames < frames; ++from) {
    if (!quiet(from) || quiet(from - 1)) continue;
    int64_t to = from;
    while (to < end && quiet(to)) ++to;
    if (to == end) return;  // no sound after it, or not yet
    int64_t playing = 0;
    if (to - from >= kMinHoleFrames && to - from <= kMaxHoleFrames)
      for (int64_t i = from; i < to; ++i) playing += sum(size_t(i) * 2) != 0.0f || sum(size_t(i) * 2 + 1) != 0.0f;
    if (playing * 4 >= (to - from) * 3) {
      const int64_t last = std::min(end, to + kHoleFadeFrames);
      for (int64_t i = std::max<int64_t>(0, from - kHoleFadeFrames); i < last; ++i) {
        const int64_t away = i < from ? from - i : i >= to ? i - to + 1 : 0;  // frames outside the hole
        const float keep = float(away) / float(kHoleFadeFrames + 1);
        for (size_t s = size_t(i) * 2; s < size_t(i) * 2 + 2; ++s) sys[s] = sys[s] * keep + sum(s) * (1.0f - keep);
      }
    }
    from = to;
  }
}

size_t AudioMixer::pull(int64_t up_to, std::vector<float>& out, const std::vector<int>& stems,
                        std::vector<std::vector<float>>& stem_out) {
  std::lock_guard lock(mu_);
  out.clear();
  stem_out.assign(stems.size(), {});
  if (up_to <= position_) return 0;
  const size_t n = size_t(up_to - position_);
  fill_holes(int64_t(n));
  out.assign(n * 2, 0.0f);
  for (size_t k = 0; k < stems.size(); ++k) {
    std::vector<float>& s = stem_out[k];
    s.assign(n * 2, 0.0f);
    for (size_t src = 0; src < queued_.size(); ++src) {
      if (keys_[src] != stems[k]) continue;
      const std::vector<float>& q = queued_[src];
      const size_t take = std::min(q.size(), n * 2);
      for (size_t i = 0; i < take; ++i) s[i] += q[i];
    }
    for (float& v : s) v = std::clamp(v, -1.0f, 1.0f);
  }
  for (size_t src = 0; src < queued_.size(); ++src) {
    std::vector<float>& q = queued_[src];
    const size_t take = std::min(q.size(), n * 2);
    if (in_mix_[src])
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

ProgramActivation program_activation(uint32_t include_pid, uint32_t exclude_pid) {
  if (include_pid != 0) return {ProgramLoopback::Include, include_pid};
  if (exclude_pid != 0) return {ProgramLoopback::Exclude, exclude_pid};
  return {ProgramLoopback::Endpoint, 0};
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

const ProcessEntry* find_process(const std::vector<ProcessEntry>& procs, uint32_t pid) {
  for (const ProcessEntry& p : procs)
    if (p.pid == pid) return &p;
  return nullptr;
}

bool in_process_tree(const std::vector<ProcessEntry>& procs, uint32_t pid, uint32_t root, bool unknown_times) {
  const ProcessEntry* cur = find_process(procs, pid);
  for (int depth = 0; depth < 64 && cur; ++depth) {
    const ProcessEntry* par = find_process(procs, cur->parent);
    if (!par || par == cur) return false;
    const bool known = cur->created != 0 && par->created != 0;
    if (known ? par->created >= cur->created : !unknown_times) return false;
    if (par->pid == root) return true;
    cur = par;
  }
  return false;
}

bool same_instance(const LiveSource& s, const ProcessEntry& p) {
  return s.pid == p.pid && (s.created == 0 || p.created == 0 || s.created == p.created);
}

AppPlan plan_app_sources(const std::vector<std::wstring>& entries, uint32_t window_pid,
                         const std::vector<ProcessEntry>& procs, const std::vector<uint32_t>& playing,
                         const std::vector<LiveSource>& live, const std::vector<LiveSource>& tried) {
  AppPlan plan;
  if (procs.empty()) return plan;  // the snapshot failed: it says nothing, so nothing is opened or retired
  struct Res {
    size_t entry;
    const ProcessEntry* proc;
  };
  std::vector<Res> res;
  for (size_t i = 0; i < entries.size(); ++i) {
    const uint32_t pid = entries[i] == kRecordedWindowApp ? window_pid : choose_app_pid(procs, entries[i], playing);
    const ProcessEntry* p = pid != 0 ? find_process(procs, pid) : nullptr;  // pid 0 is the idle process, not a program
    if (!p) continue;
    plan.found = true;
    if (std::none_of(res.begin(), res.end(), [&](const Res& r) { return r.proc->pid == p->pid; })) res.push_back({i, p});
  }
  // An instance whose source ended or failed is not tried again; its children may then be recorded themselves.
  std::vector<Res> cand;
  for (const Res& r : res)
    if (std::none_of(tried.begin(), tried.end(), [&](const LiveSource& t) { return same_instance(t, *r.proc); }))
      cand.push_back(r);
  // The topmost chosen processes.
  std::vector<Res> roots;
  for (const Res& r : cand)
    if (std::none_of(cand.begin(), cand.end(),
                     [&](const Res& o) { return o.proc->pid != r.proc->pid && in_process_tree(procs, r.proc->pid, o.proc->pid); }))
      roots.push_back(r);
  auto live_of = [&](const ProcessEntry& p) -> const LiveSource* {
    for (const LiveSource& l : live)
      if (same_instance(l, p)) return &l;
    return nullptr;
  };
  for (const Res& r : roots) {
    if (live_of(*r.proc)) continue;
    const bool covered = std::any_of(live.begin(), live.end(),
                                     [&](const LiveSource& l) { return in_process_tree(procs, r.proc->pid, l.pid); });
    if (!covered) plan.open.push_back({r.entry, r.proc->pid});
  }
  for (const LiveSource& l : live) {
    const ProcessEntry* p = find_process(procs, l.pid);
    bool retire = !p || !same_instance(l, *p);  // the process is gone
    for (const Res& r : roots) {
      if (retire || r.proc->pid == l.pid) continue;
      const LiveSource* parent = live_of(*r.proc);
      if (parent && parent->ready && in_process_tree(procs, l.pid, r.proc->pid)) retire = true;
    }
    if (retire) plan.retire.push_back(l.pid);
  }
  return plan;
}

}  // namespace javil
