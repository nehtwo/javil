#include "core/settings_model.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "core/ipc.h"
#include "core/replay_logic.h"

namespace javil {

RebindVerdict decide_rebind(const std::array<Hotkey, kHotkeyActionCount>& keys, HotkeyAction self, Hotkey h,
                            const std::function<std::optional<LRESULT>()>& ask_tray) {
  if (h.empty()) return {true, L""};
  if (auto other = find_conflict(keys, self, h)) {
    return {false, L"ALREADY USED BY " + std::wstring(action_label(*other)) + L"."};
  }
  const std::optional<LRESULT> reply = ask_tray();
  if (!reply) return {true, L"JAVIL IS NOT RUNNING. KEY SAVED, ACTIVE ON NEXT START."};
  switch (*reply) {
    case kTryHotkeyOk: return {true, L""};
    case kTryHotkeyInUse: return {true, L"ANOTHER APP ALSO USES THIS KEY. BOTH MAY REACT."};
    case kTryHotkeyNotAllowed: return {false, L"THAT KEY CAN'T BE A HOTKEY. PICK ANOTHER."};
  }
  return {false, L"JAVIL DID NOT ANSWER. KEY NOT SAVED. TRY AGAIN."};
}

uint32_t keys_not_held(const std::array<Hotkey, kHotkeyActionCount>& keys, LRESULT reply, bool replay_on) {
  if (!(reply & kQueryHeldValid)) return 0;
  uint32_t out = 0;
  for (int i = 0; i < static_cast<int>(HotkeyAction::Stop); ++i) {
    if (i == static_cast<int>(HotkeyAction::SaveReplay) && !replay_on) continue;
    if (!keys[size_t(i)].empty() && !(reply & (LRESULT(1) << i))) out |= 1u << i;
  }
  return out;
}

std::wstring keys_in_use_message(uint32_t not_held) {
  int count = 0, first = -1;
  for (int i = 0; i < kHotkeyActionCount; ++i)
    if (not_held & (1u << i)) {
      if (first < 0) first = i;
      ++count;
    }
  if (count == 0) return {};
  if (count > 1) return std::to_wstring(count) + L" KEYS IN USE BY ANOTHER APP. PICK OTHERS.";
  std::wstring m = std::wstring(action_label(HotkeyAction(first))) + L": IN USE BY ANOTHER APP.";
  constexpr std::wstring_view kAdvice = L" PICK ANOTHER.";
  if (m.size() + kAdvice.size() <= kKeyMessageChars) m += kAdvice;
  return m;
}

std::vector<int> fps_radio_values(const std::vector<int>& choices, int saved) {
  std::vector<int> v = choices;
  if (std::find(v.begin(), v.end(), saved) == v.end()) {
    v.push_back(saved);
    std::sort(v.begin(), v.end());
  }
  return v;
}

std::wstring elide_left(const std::wstring& s, size_t max_chars) {
  if (s.size() <= max_chars) return s;
  if (max_chars <= 3) return std::wstring(max_chars, L'.');
  std::wstring tail = s.substr(s.size() - (max_chars - 3));
  const size_t sep = tail.find(L'\\');
  if (sep != std::wstring::npos && sep + 1 < tail.size()) tail.erase(0, sep);
  return L"..." + tail;
}

std::wstring app_choice_label(const std::wstring& exe, size_t max_chars) {
  if (exe.empty()) return kRecordedWindowsApp;
  if (exe.size() <= max_chars || max_chars <= 3) return exe;
  return exe.substr(0, max_chars - 3) + L"...";
}

std::wstring device_label(const std::wstring& name, size_t max_chars) {
  std::wstring up = name;
  for (wchar_t& c : up) c = wchar_t(std::towupper(c));
  if (up.size() <= max_chars) return up;
  if (max_chars <= 3) return std::wstring(max_chars, L'.');
  up.resize(max_chars - 3);
  while (!up.empty() && up.back() == L' ') up.pop_back();
  return up + L"...";
}

std::vector<std::wstring> app_picker_rows(const std::vector<std::wstring>& apps) {
  std::vector<std::wstring> rows{kRecordedWindowsApp};
  rows.insert(rows.end(), apps.begin(), apps.end());
  return rows;
}

int app_picker_selected(const std::vector<std::wstring>& apps, const std::wstring& exe) {
  if (exe.empty()) return 0;
  auto it = std::find(apps.begin(), apps.end(), exe);
  return it == apps.end() ? -1 : int(it - apps.begin()) + 1;
}

std::wstring app_picker_choice(const std::vector<std::wstring>& apps, int row) {
  if (row <= 0 || row > int(apps.size())) return L"";
  return apps[size_t(row - 1)];
}

std::vector<std::wstring> normalize_exe_names(const std::vector<std::wstring>& paths) {
  std::vector<std::wstring> names;
  for (const std::wstring& p : paths) {
    const size_t slash = p.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? p : p.substr(slash + 1);
    if (name.empty()) continue;
    CharLowerBuffW(name.data(), DWORD(name.size()));
    if (name == L"javil.exe") continue;
    names.push_back(std::move(name));
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  return names;
}

namespace {
struct ResEntry {
  ResolutionCap cap;
  const wchar_t* label;
};
constexpr ResEntry kRes[kResolutionCount] = {{ResolutionCap::Original, L"ORIGINAL"}, {ResolutionCap::P2160, L"2160"},
                                             {ResolutionCap::P1440, L"1440"},        {ResolutionCap::P1080, L"1080"},
                                             {ResolutionCap::P720, L"720"},          {ResolutionCap::P480, L"480"}};
}  // namespace

ResolutionCap resolution_at(int i) { return kRes[std::clamp(i, 0, kResolutionCount - 1)].cap; }

int resolution_index(ResolutionCap cap) {
  for (int i = 0; i < kResolutionCount; ++i)
    if (kRes[i].cap == cap) return i;
  return 0;
}

std::wstring_view resolution_label(ResolutionCap cap) { return kRes[resolution_index(cap)].label; }

std::wstring_view encoder_label(VideoEncoder e) {
  return e == VideoEncoder::Cpu ? L"CPU (SOFTWARE)" : L"GPU (HARDWARE)";
}

int bitrate_mb_per_minute(int mbps) {
  const double mb = double(mbps) * 60.0 / 8.0;
  return mb >= 100.0 ? int(std::lround(mb / 10.0)) * 10 : int(std::lround(mb / 5.0)) * 5;
}

const wchar_t* bitrate_band(int mbps) {
  if (mbps <= 10) return L"DESKTOP AND SLIDES";
  if (mbps <= 20) return L"EVERYDAY RECORDING";
  if (mbps <= 35) return L"GOOD FOR MOST GAMES";
  if (mbps <= 60) return L"FAST GAMES";
  return L"NEAR LOSSLESS";
}

std::wstring bitrate_info_text(int mbps) {
  return std::to_wstring(mbps) + L" MBPS \u00b7 ABOUT " + std::to_wstring(bitrate_mb_per_minute(mbps)) +
         L" MB A MINUTE \u00b7 " + bitrate_band(mbps);
}

std::vector<ReplayGameRow> replay_game_rows(const GameRules& rules, const std::vector<std::wstring>& seen,
                                            const std::vector<std::wstring>& added,
                                            const std::vector<std::wstring>& excluded) {
  GameRules lib;  // library folders only: whether a path is recognised on its own
  lib.folders = rules.folders;
  lib.excluded = excluded;
  GameRules all = lib;
  all.added = added;
  std::vector<ReplayGameRow> rows;
  auto find = [&](const std::wstring& path) -> ReplayGameRow* {
    const std::wstring key = normalize_exe(path);
    for (ReplayGameRow& r : rows)
      if (normalize_exe(r.path) == key) return &r;
    return nullptr;
  };
  for (const std::wstring& a : added) {
    if (a.empty() || find(a)) continue;
    ReplayGameRow r;
    r.path = a;
    r.added = true;
    r.detected = classify_game(lib, a).has_value();  // a library also finds it: [ X ] has to exclude it
    r.name = game_display_name(all, a);
    rows.push_back(std::move(r));
  }
  for (const std::wstring& p : seen) {
    const std::optional<GameSource> src = classify_game(lib, p);
    if (!src) continue;
    if (ReplayGameRow* r = find(p)) {
      r->detected = true;
      continue;
    }
    ReplayGameRow r;
    r.path = p;
    r.detected = true;
    r.source = *src;
    r.name = game_display_name(lib, p);
    rows.push_back(std::move(r));
  }
  auto lower = [](std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(std::towlower(c));
    return s;
  };
  std::sort(rows.begin(), rows.end(), [&](const ReplayGameRow& a, const ReplayGameRow& b) {
    const std::wstring an = lower(a.name), bn = lower(b.name);
    return an != bn ? an < bn : normalize_exe(a.path) < normalize_exe(b.path);
  });
  return rows;
}

void remove_replay_game(Settings& s, const ReplayGameRow& row) {
  const std::wstring key = normalize_exe(row.path);
  auto same = [&](const std::wstring& p) { return normalize_exe(p) == key; };
  if (row.added)
    s.replay_games.erase(std::remove_if(s.replay_games.begin(), s.replay_games.end(), same), s.replay_games.end());
  if (row.detected && std::none_of(s.replay_excluded.begin(), s.replay_excluded.end(), same))
    s.replay_excluded.push_back(row.path);
}

void add_replay_game(Settings& s, const std::wstring& path) {
  const std::wstring key = normalize_exe(path);
  auto same = [&](const std::wstring& p) { return normalize_exe(p) == key; };
  s.replay_excluded.erase(std::remove_if(s.replay_excluded.begin(), s.replay_excluded.end(), same),
                          s.replay_excluded.end());
  if (std::none_of(s.replay_games.begin(), s.replay_games.end(), same)) s.replay_games.push_back(path);
}

ReplayListPos replay_list_select(ReplayListPos p, int count, int rows, int delta) {
  p.sel = std::clamp(p.sel + delta, 0, std::max(0, count - 1));
  p.top = std::clamp(p.top, 0, std::max(0, count - rows));
  if (p.sel < p.top) p.top = p.sel;
  if (p.sel >= p.top + rows) p.top = p.sel - rows + 1;
  return p;
}

ReplayListPos replay_list_scroll(ReplayListPos p, int count, int rows, int delta) {
  p.top = std::clamp(p.top + delta, 0, std::max(0, count - rows));
  p.sel = std::clamp(p.sel, p.top, p.top + rows - 1);
  p.sel = std::clamp(p.sel, 0, std::max(0, count - 1));
  return p;
}

ReplayListPos replay_list_after_rebuild(const std::vector<ReplayGameRow>& old_rows,
                                        const std::vector<ReplayGameRow>& new_rows, ReplayListPos old, int rows) {
  const auto find = [&](size_t old_index) -> int {
    if (old_index >= old_rows.size()) return -1;
    const std::wstring key = normalize_exe(old_rows[old_index].path);
    for (size_t i = 0; i < new_rows.size(); ++i)
      if (normalize_exe(new_rows[i].path) == key) return int(i);
    return -1;
  };
  ReplayListPos p = old;
  if (const int s = find(size_t(std::max(old.sel, 0))); s >= 0) p.sel = s;
  if (const int t = find(size_t(std::max(old.top, 0))); t >= 0) p.top = t;
  return replay_list_select(p, int(new_rows.size()), rows, 0);
}

int replay_step(int minutes, int delta) { return std::clamp(minutes + delta, kReplayMinMinutes, kReplayMaxMinutes); }

int replay_custom_start(int minutes) { return clamp_replay_minutes(minutes); }

}  // namespace javil
