#pragma once
// SEPARATE TRACKS with all system sound: which program's sound goes in which track (Game, Discord, Browser, Other), and
// which processes are captured for it. Pure logic: no WASAPI, no process calls.
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "core/audio_mix.h"
#include "core/game_detect.h"
#include "core/settings.h"

namespace javil {

enum class SoundGroup : int { Game, Discord, Browser, Other };  // in track order; the stem key is kGroupKey0 + this

// The groups apply: SEPARATE TRACKS with all system sound. Otherwise sound is recorded without them.
bool uses_sound_groups(const Settings& s);
// The group of a program: a recognised game first, then by its file name. nullopt: javil itself, never captured.
// `path` is the exe's full path, empty when it cannot be read; `exe` is the process list's file name, used then.
std::optional<SoundGroup> sound_group(const GameRules& r, std::wstring_view path, std::wstring_view exe);

struct SoundProgram {  // a process that owns a sound session
  uint32_t pid;
  SoundGroup group;
};
struct GroupPlan {
  std::vector<SoundProgram> open;  // processes to give a source, most important first
  std::vector<uint32_t> retire;    // pids of live sources to stop
  std::vector<SoundProgram> keep;  // live sources that stay, with their group now: a game can be named after its start
};
// Process loopback records a pid and its whole process tree, so every program is put in one track only:
//  - `game_pid` (the game a replay was told of, 0: none) and everything below it is Game.
//  - An Other program above one of another group (Explorer or Steam above a game) is left out; it stays in the mix.
//  - Any other program below a recorded one is recorded by that one, in its group.
// Then the first kMaxGroupSources by group, creation time and pid are wanted: `retire` is what is live and not wanted,
// `open` what is wanted and not live, `keep` what is both. `tried` are the instances whose source ended or failed:
// never opened again, and they cover no child. A parent counts when it runs and is not known to be newer than its child. An empty `procs` (a
// failed snapshot) changes nothing.
GroupPlan plan_group_sources(const std::vector<SoundProgram>& programs, uint32_t game_pid,
                             const std::vector<ProcessEntry>& procs, const std::vector<LiveSource>& live,
                             const std::vector<LiveSource>& tried);

}  // namespace javil
