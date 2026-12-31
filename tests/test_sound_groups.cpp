#include <string>
#include <vector>

#include "check.h"
#include "core/sound_groups.h"

using namespace javil;
using Pids = std::vector<uint32_t>;
using Live = std::vector<LiveSource>;
using Procs = std::vector<ProcessEntry>;
constexpr SoundGroup G = SoundGroup::Game, D = SoundGroup::Discord, B = SoundGroup::Browser, O = SoundGroup::Other;

static Pids opened(const GroupPlan& p) {
  Pids out;
  for (const SoundProgram& s : p.open) out.push_back(s.pid);
  return out;
}

TEST(sound_groups_apply_with_separate_tracks_and_system_sound) {
  Settings s;
  for (const bool separate : {false, true})
    for (const bool system : {false, true}) {
      s.separate_tracks = separate;
      s.system_sound = system;
      CHECK_EQ(uses_sound_groups(s), separate && system);
    }
}

TEST(sound_group_by_program) {
  GameRules r;
  r.folders.push_back({L"c:\\steam\\steamapps\\common\\", GameSource::Steam, false});
  r.added = {L"C:\\Games\\chrome.exe"};
  const auto of = [&](const wchar_t* path, const wchar_t* exe) { return sound_group(r, path, exe); };
  CHECK(of(L"C:\\Steam\\steamapps\\common\\Portal 2\\portal2.exe", L"portal2.exe") == G);
  CHECK(of(L"C:\\Games\\chrome.exe", L"chrome.exe") == G);  // a game first, whatever its name
  for (const wchar_t* exe : {L"Discord.exe", L"DiscordPTB.exe", L"DiscordCanary.exe"})
    CHECK(of((std::wstring(L"C:\\Apps\\") + exe).c_str(), exe) == D);
  for (const wchar_t* exe : {L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe",
                             L"Arc.exe", L"ZEN.EXE"})
    CHECK(of((std::wstring(L"C:\\Apps\\") + exe).c_str(), exe) == B);
  CHECK(of(L"C:\\Apps\\Spotify.exe", L"Spotify.exe") == O);
  CHECK(of(L"C:\\Apps\\notdiscord.exe", L"notdiscord.exe") == O);
  CHECK(!of(L"C:\\Apps\\Javil.exe", L"Javil.exe"));
  CHECK(of(L"", L"discord.exe") == D);  // the path could not be read
  CHECK(!of(L"", L"javil.exe"));
}

TEST(plan_groups_game_pid_and_children) {
  // The game's paths cannot be read, nor can the child's creation time.
  const Procs procs{{10, 1, L"game.exe", 5}, {11, 10, L"voice.exe", 0}, {20, 1, L"spotify.exe", 6}};
  const auto one = plan_group_sources({{20, O}, {11, O}}, 10, procs, {}, {});
  CHECK((opened(one) == Pids{11, 20}));
  CHECK(!one.open.empty() && one.open[0].group == G);
  const auto both = plan_group_sources({{10, O}, {11, O}}, 10, procs, {}, {});
  CHECK((opened(both) == Pids{10}));  // the game's own source records its child too
  CHECK(!both.open.empty() && both.open[0].group == G);
  const auto none = plan_group_sources({{11, O}}, 0, procs, {}, {});
  CHECK(none.open.size() == 1 && none.open[0].group == O);  // no game named
}

TEST(plan_groups_other_parent_left_out) {
  // Explorer above Steam above the game, and above Spotify.
  const Procs procs{{1, 0, L"explorer.exe", 1}, {2, 1, L"steam.exe", 2}, {3, 2, L"game.exe", 3},
                    {4, 1, L"spotify.exe", 4}};
  CHECK((opened(plan_group_sources({{1, O}, {2, O}, {3, G}}, 0, procs, {}, {})) == Pids{3}));
  CHECK((opened(plan_group_sources({{1, O}, {3, G}, {4, O}}, 0, procs, {}, {})) == Pids{3, 4}));  // Spotify on its own
  CHECK((opened(plan_group_sources({{1, O}, {4, O}}, 0, procs, {}, {})) == Pids{1}));  // one source hears both
  // Steam was being recorded when the game's session appeared.
  const auto p = plan_group_sources({{2, O}, {3, G}}, 0, procs, {{2, 2, true}}, {});
  CHECK((opened(p) == Pids{3}));
  CHECK((p.retire == Pids{2}));
}

TEST(plan_groups_other_parent_left_out_with_unknown_times) {
  // The game hides its creation time: Steam above it is still left out, or the game would be in Other as well.
  const Procs procs{{2, 1, L"steam.exe", 2}, {3, 2, L"game.exe", 0}};
  CHECK((opened(plan_group_sources({{2, O}, {3, G}}, 0, procs, {}, {})) == Pids{3}));
  // The same when the game's own source has failed: its sound is not put in Other instead.
  CHECK(opened(plan_group_sources({{2, O}, {3, G}}, 0, procs, {}, {{3, 0, false}})).empty());
}

TEST(plan_groups_same_group_child_folds) {
  const Procs procs{{5, 1, L"chrome.exe", 5}, {6, 5, L"chrome.exe", 6}};
  CHECK((opened(plan_group_sources({{6, B}, {5, B}}, 0, procs, {}, {})) == Pids{5}));
}

TEST(plan_groups_named_parent_keeps_child) {
  const Procs procs{{5, 1, L"discord.exe", 5}, {6, 5, L"chrome.exe", 6}};
  const auto p = plan_group_sources({{6, B}, {5, D}}, 0, procs, {}, {});
  CHECK((opened(p) == Pids{5}));
  CHECK(!p.open.empty() && p.open[0].group == D);
}

TEST(plan_groups_cap_and_order) {
  Procs procs;
  std::vector<SoundProgram> programs;
  Live live;
  for (uint32_t i = 0; i < 16; ++i) {
    procs.push_back({100 + i, 1, L"other.exe", 10 + i});
    programs.push_back({100 + i, O});
    live.push_back({100 + i, 10 + i, true});
  }
  CHECK(plan_group_sources(programs, 0, procs, live, {}).open.empty());
  CHECK(plan_group_sources(programs, 0, procs, live, {}).retire.empty());
  procs.push_back({200, 1, L"game.exe", 99});
  programs.push_back({200, G});
  const auto p = plan_group_sources(programs, 0, procs, live, {});
  CHECK((opened(p) == Pids{200}));
  CHECK((p.retire == Pids{115}));  // the newest Other gives way
  procs.push_back({201, 1, L"chrome.exe", 3});
  procs.push_back({202, 1, L"discord.exe", 4});
  const auto order = plan_group_sources({{100, O}, {201, B}, {202, D}, {200, G}}, 0, procs, {}, {});
  CHECK((opened(order) == Pids{200, 202, 201, 100}));
}

TEST(plan_groups_stale_parent) {
  // Pid 50 was the launcher that started the game and exited; Spotify has it now.
  const Procs procs{{3, 50, L"game.exe", 10}, {50, 1, L"spotify.exe", 99}};
  CHECK((opened(plan_group_sources({{3, G}, {50, O}}, 0, procs, {}, {})) == Pids{3, 50}));
}

TEST(plan_groups_tried_not_reopened) {
  const Procs procs{{5, 1, L"chrome.exe", 5}, {6, 5, L"chrome.exe", 6}};
  CHECK(plan_group_sources({{5, B}}, 0, procs, {}, {{5, 5, false}}).open.empty());
  CHECK((opened(plan_group_sources({{5, B}}, 0, procs, {}, {{5, 4, false}})) == Pids{5}));  // an older program's pid
  CHECK((opened(plan_group_sources({{5, B}, {6, B}}, 0, procs, {}, {{5, 5, false}})) == Pids{6}));  // not covered
}

TEST(plan_groups_gone_and_restarted) {
  const Procs procs{{5, 1, L"spotify.exe", 50}};
  const auto p = plan_group_sources({{5, O}, {7, O}}, 0, procs, {{5, 20, true}, {7, 7, true}}, {});
  CHECK((opened(p) == Pids{5}));        // the pid is another program's now
  CHECK((p.retire == Pids{5, 7}));
  // A session that closed: its source stops.
  CHECK((plan_group_sources({}, 0, procs, {{5, 50, true}}, {}).retire == Pids{5}));
  // Two sessions of one process: one source.
  CHECK((opened(plan_group_sources({{5, O}, {5, O}}, 0, procs, {}, {})) == Pids{5}));
}

TEST(plan_groups_live_program_becomes_the_game) {
  // Recorded as Other until the replay is told that it is the game, then as Other again.
  const Procs procs{{10, 1, L"game.exe", 5}, {20, 1, L"spotify.exe", 6}};
  const Live live{{10, 5, true}, {20, 6, true}};
  const auto p = plan_group_sources({{10, O}, {20, O}}, 10, procs, live, {});
  CHECK(p.open.empty() && p.retire.empty());
  CHECK(p.keep.size() == 2 && p.keep[0].pid == 10 && p.keep[0].group == G);
  CHECK(p.keep.size() == 2 && p.keep[1].pid == 20 && p.keep[1].group == O);
  const auto q = plan_group_sources({{10, O}, {20, O}}, 0, procs, live, {});
  CHECK(q.keep.size() == 2 && q.keep[0].pid == 10 && q.keep[0].group == O);
}

TEST(plan_groups_empty_snapshot_changes_nothing) {
  const auto p = plan_group_sources({{5, O}, {6, G}}, 6, {}, {{5, 5, true}}, {});
  CHECK(p.open.empty() && p.retire.empty());
}
