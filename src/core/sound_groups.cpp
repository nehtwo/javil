#include "core/sound_groups.h"

#include <windows.h>

#include <algorithm>
#include <tuple>

namespace javil {
namespace {

constexpr std::wstring_view kDiscord[] = {L"discord.exe", L"discordptb.exe", L"discordcanary.exe"};
constexpr std::wstring_view kBrowsers[] = {L"chrome.exe", L"msedge.exe",  L"firefox.exe", L"brave.exe",
                                           L"opera.exe",  L"vivaldi.exe", L"arc.exe",     L"zen.exe"};

bool same_name(std::wstring_view a, std::wstring_view b) {
  return CompareStringOrdinal(a.data(), int(a.size()), b.data(), int(b.size()), TRUE) == CSTR_EQUAL;
}

template <size_t N>
bool one_of(const std::wstring_view (&names)[N], std::wstring_view exe) {
  return std::any_of(std::begin(names), std::end(names), [&](std::wstring_view n) { return same_name(n, exe); });
}

bool holds(const std::vector<LiveSource>& sources, const ProcessEntry& p) {
  return std::any_of(sources.begin(), sources.end(), [&](const LiveSource& s) { return same_instance(s, p); });
}

}  // namespace

bool uses_sound_groups(const Settings& s) { return s.separate_tracks && s.system_sound; }

std::optional<SoundGroup> sound_group(const GameRules& r, std::wstring_view path, std::wstring_view exe) {
  if (!path.empty()) exe = path.substr(path.find_last_of(L"\\/") + 1);  // npos + 1 is 0: the whole path
  if (same_name(exe, L"javil.exe")) return std::nullopt;
  if (!path.empty() && classify_game(r, path)) return SoundGroup::Game;
  if (one_of(kDiscord, exe)) return SoundGroup::Discord;
  if (one_of(kBrowsers, exe)) return SoundGroup::Browser;
  return SoundGroup::Other;
}

GroupPlan plan_group_sources(const std::vector<SoundProgram>& programs, uint32_t game_pid,
                             const std::vector<ProcessEntry>& procs, const std::vector<LiveSource>& live,
                             const std::vector<LiveSource>& tried) {
  GroupPlan plan;
  if (procs.empty()) return plan;
  struct Program {
    const ProcessEntry* proc;
    SoundGroup group;
  };
  // A protected game may hide its creation time, so an unknown one does not rule a parent out here: a program left out
  // of its track for that is still in the mix, while one counted twice would be in a wrong track.
  const auto below = [&](const Program& child, const Program& parent) {
    return in_process_tree(procs, child.proc->pid, parent.proc->pid, true);
  };

  std::vector<Program> all;  // every running program with a session, once
  for (const SoundProgram& s : programs) {
    const ProcessEntry* p = s.pid != 0 ? find_process(procs, s.pid) : nullptr;
    if (!p || std::any_of(all.begin(), all.end(), [&](const Program& o) { return o.proc == p; })) continue;
    const bool game = game_pid != 0 && (s.pid == game_pid || in_process_tree(procs, s.pid, game_pid, true));
    all.push_back({p, game ? SoundGroup::Game : s.group});
  }
  // Without what was tried already, and without an Other program above one of another group (tried or not).
  std::vector<Program> kept;
  for (const Program& p : all) {
    const bool above_named = p.group == SoundGroup::Other && std::any_of(all.begin(), all.end(), [&](const Program& o) {
                               return o.group != SoundGroup::Other && below(o, p);
                             });
    if (!above_named && !holds(tried, *p.proc)) kept.push_back(p);
  }
  // Without what a kept program above it records already.
  std::vector<Program> wanted;
  for (const Program& p : kept)
    if (std::none_of(kept.begin(), kept.end(), [&](const Program& o) { return below(p, o); })) wanted.push_back(p);
  std::sort(wanted.begin(), wanted.end(), [](const Program& a, const Program& b) {
    return std::tie(a.group, a.proc->created, a.proc->pid) < std::tie(b.group, b.proc->created, b.proc->pid);
  });
  if (wanted.size() > size_t(kMaxGroupSources)) wanted.resize(size_t(kMaxGroupSources));

  for (const Program& p : wanted)
    (holds(live, *p.proc) ? plan.keep : plan.open).push_back({p.proc->pid, p.group});
  for (const LiveSource& l : live)
    if (std::none_of(wanted.begin(), wanted.end(), [&](const Program& p) { return same_instance(l, *p.proc); }))
      plan.retire.push_back(l.pid);
  return plan;
}

}  // namespace javil
