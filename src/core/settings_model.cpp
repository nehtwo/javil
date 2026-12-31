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

std::wstring app_choice_label(const std::wstring& entry, size_t max_chars) {
  if (entry.empty() || entry == kRecordedWindowApp) return kRecordedWindowsApp;
  if (entry.size() <= max_chars || max_chars <= 3) return entry;
  return entry.substr(0, max_chars - 3) + L"...";
}

std::wstring app_choices_label(const std::vector<std::wstring>& entries, size_t max_chars) {
  if (entries.empty()) return kNoPrograms;
  if (entries.size() == 1) return app_choice_label(entries[0], max_chars);
  const std::wstring more = L" + " + std::to_wstring(entries.size() - 1) + L" MORE";
  const size_t room = max_chars > more.size() ? max_chars - more.size() : 0;
  std::wstring first = app_choice_label(entries[0], room);
  if (first == kRecordedWindowsApp && first.size() > room) first = L"WINDOW'S APP";
  return first + more;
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

const wchar_t* app_picker_note(bool any_playing, bool refused) {
  return refused ? kMaxAppsNote : any_playing ? kAppsHintNote : kNoAppsNote;
}

namespace {
// kRecordedWindowApp first, then sorted.
void sort_app_entries(std::vector<std::wstring>& v) {
  std::sort(v.begin(), v.end(), [](const std::wstring& a, const std::wstring& b) {
    const bool wa = a == kRecordedWindowApp, wb = b == kRecordedWindowApp;
    return wa != wb ? wa : a < b;
  });
}
bool has(const std::vector<std::wstring>& v, const std::wstring& x) { return std::find(v.begin(), v.end(), x) != v.end(); }
}  // namespace

std::vector<std::wstring> app_picker_entries(const std::vector<std::wstring>& playing,
                                             const std::vector<std::wstring>& ticked) {
  std::vector<std::wstring> rest, mine;
  for (const std::wstring& t : ticked)
    if (t != kRecordedWindowApp && !has(mine, t)) mine.push_back(t);
  std::sort(mine.begin(), mine.end());
  for (const std::wstring& p : playing)
    if (p != kRecordedWindowApp && !has(mine, p) && !has(rest, p)) rest.push_back(p);
  std::sort(rest.begin(), rest.end());
  std::vector<std::wstring> out{kRecordedWindowApp};
  out.insert(out.end(), mine.begin(), mine.end());
  out.insert(out.end(), rest.begin(), rest.end());
  return out;
}

std::vector<std::wstring> app_picker_rows(const std::vector<std::wstring>& entries,
                                          const std::vector<std::wstring>& ticked) {
  std::vector<std::wstring> rows;
  for (const std::wstring& e : entries)
    rows.push_back((has(ticked, e) ? L"[x] " : L"[ ] ") + (e == kRecordedWindowApp ? std::wstring(kRecordedWindowsApp) : e));
  return rows;
}

AppToggle app_picker_toggle(const std::vector<std::wstring>& ticked, const std::wstring& entry) {
  AppToggle t;
  t.ticked = ticked;
  auto it = std::find(t.ticked.begin(), t.ticked.end(), entry);
  if (it != t.ticked.end()) {
    t.ticked.erase(it);
  } else if (t.ticked.size() >= kMaxAppExes) {
    t.refused = true;
  } else {
    t.ticked.push_back(entry);
    sort_app_entries(t.ticked);
  }
  return t;
}

bool apply_app_choice(Settings& s, const std::vector<std::wstring>& ticked) {
  const bool off = ticked.empty() && s.app_sound;
  if (ticked == s.app_exes && !off) return false;
  s.app_exes = ticked;
  if (ticked.empty()) s.app_sound = false;
  return true;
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

std::wstring resolution_text(ResolutionCap cap) {
  return std::wstring(kRes[resolution_index(cap)].label) + (cap == ResolutionCap::Original ? L"" : L"P");
}

int bitrate_mb_per_minute(int mbps, int tracks) {
  const double mb = (double(mbps) + std::max(tracks - 1, 0) * kTrackBitsPerSecond / 1e6) * 60.0 / 8.0;
  return mb >= 100.0 ? int(std::lround(mb / 10.0)) * 10 : int(std::lround(mb / 5.0)) * 5;
}

const wchar_t* bitrate_band(int mbps) {
  if (mbps <= 10) return L"DESKTOP AND SLIDES";
  if (mbps <= 20) return L"EVERYDAY RECORDING";
  if (mbps <= 35) return L"GOOD FOR MOST GAMES";
  if (mbps <= 60) return L"FAST GAMES";
  return L"NEAR LOSSLESS";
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

int replay_custom_start(int minutes) { return clamp_replay_minutes(minutes); }

std::wstring mic_level_text(bool mic_on, bool running, float level) {
  if (!mic_on) return L"OFF";
  if (!running) return L"--";
  return std::to_wstring(std::lround(60.0f * std::clamp(level, 0.0f, 1.0f)) - 60) + L" DB";
}

int replay_dot_rows(int mbps) { return std::clamp(int(std::lround(mbps * 6 / 100.0)), 1, 6); }

std::vector<uint8_t> replay_dots(int w, int h, int minutes, int rows) {
  std::vector<uint8_t> cells(size_t(w * h), 0);
  for (int c = 0; c < 60; ++c)
    for (int r = 0; r < 6; ++r) {
      const int x = 5 + c * 8, y = h - 3 - r * 5;
      const int reach = c >= 60 - minutes && r < rows ? 2 : 0;
      for (int dy = -reach; dy <= reach; ++dy)
        for (int dx = -reach; dx <= reach; ++dx)
          if (std::abs(dx) + std::abs(dy) < 4) cells[size_t((y + dy) * w + x + dx)] = 1;  // no corners
    }
  return cells;
}

std::wstring replay_key_short(const Hotkey& h) {
  if (h.empty()) return hotkey_to_string(h);
  std::wstring s;
  if (h.mods & MOD_CONTROL) s += L"C+";
  if (h.mods & MOD_ALT) s += L"A+";
  if (h.mods & MOD_SHIFT) s += L"S+";
  if (h.mods & MOD_WIN) s += L"W+";
  return s + hotkey_to_string(Hotkey{0, h.vk});
}

std::wstring key_text(const Hotkey& h, size_t max_chars) {
  const std::wstring full = hotkey_to_string(h);
  return full.size() <= max_chars ? full : replay_key_short(h).substr(0, max_chars);
}

}  // namespace javil
