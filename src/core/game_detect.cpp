#include "core/game_detect.h"

#include <windows.h>

namespace javil {
namespace {

std::wstring lower(std::wstring_view s) {
  std::wstring o(s);
  if (!o.empty()) CharLowerBuffW(o.data(), DWORD(o.size()));
  return o;
}

std::wstring slashes(std::wstring_view s) {
  std::wstring o = lower(s);
  for (auto& c : o)
    if (c == L'/') c = L'\\';
  return o;
}

bool starts_with(std::wstring_view s, std::wstring_view p) { return s.substr(0, p.size()) == p; }

std::wstring_view file_name(std::wstring_view n) {
  size_t i = n.rfind(L'\\');
  return i == std::wstring_view::npos ? n : n.substr(i + 1);
}

bool is_launcher_name(std::wstring_view n, std::wstring_view full) {
  static const wchar_t* names[] = {L"steam.exe",         L"steamwebhelper.exe", L"epicgameslauncher.exe",
                                   L"epicwebhelper.exe", L"battle.net.exe",     L"galaxyclient.exe",
                                   L"galaxyclient helper.exe", L"xboxpcapp.exe", L"xboxapp.exe",
                                   L"riotclientservices.exe", L"riotclientux.exe", L"riotclientuxrender.exe",
                                   L"riotclientcrashhandler.exe", L"leagueclient.exe", L"leagueclientux.exe",
                                   L"leagueclientuxrender.exe", L"leaguecrashhandler.exe", L"leaguecrashhandler64.exe",
                                   L"javil.exe"};
  for (auto x : names)
    if (n == x) return true;
  if (starts_with(n, L"gamingservices")) return true;
  if (n == L"agent.exe" && full.find(L"\\battle.net\\") != std::wstring_view::npos) return true;
  return false;
}

bool is_roblox(std::wstring_view n) { return n == L"robloxplayerbeta.exe"; }

bool has_redist_segment(std::wstring_view full) {
  size_t i = 0;
  while (i < full.size()) {
    size_t j = full.find(L'\\', i);
    if (j == std::wstring_view::npos) j = full.size();
    auto seg = full.substr(i, j - i);
    if (seg == L"_commonredist" || seg == L"redist" || seg == L"directx" || seg == L"vcredist") return true;
    i = j + 1;
  }
  return false;
}

// Unescapes \\ and \/ (JSON) and \\ (VDF); other escapes keep the character after the backslash dropped as is.
std::wstring unescape(std::wstring_view s) {
  std::wstring o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == L'\\' && i + 1 < s.size() && (s[i + 1] == L'\\' || s[i + 1] == L'/')) ++i;
    o += s[i];
  }
  return o;
}

// The quoted value following the quoted key `key` (case-insensitive) starting at `from`; npos when none.
// Returns the raw (still escaped) value and sets `end` past its closing quote.
bool quoted_value(std::wstring_view text, std::wstring_view lkey, size_t from, std::wstring& value, size_t& end,
                  size_t& key_pos) {
  std::wstring lt = lower(text);
  std::wstring needle = L"\"" + std::wstring(lkey) + L"\"";
  for (size_t p = lt.find(needle, from); p != std::wstring::npos; p = lt.find(needle, p + 1)) {
    size_t i = p + needle.size();
    while (i < text.size() && (text[i] == L' ' || text[i] == L'\t' || text[i] == L'\r' || text[i] == L'\n' ||
                               text[i] == L':'))
      ++i;
    if (i >= text.size() || text[i] != L'"') continue;
    size_t b = i + 1, e = b;
    while (e < text.size() && text[e] != L'"') {
      if (text[e] == L'\\' && e + 1 < text.size()) ++e;
      ++e;
    }
    if (e >= text.size()) return false;  // unterminated
    value.assign(text.substr(b, e - b));
    end = e + 1;
    key_pos = p;
    return true;
  }
  return false;
}

}  // namespace

std::wstring_view game_source_label(GameSource s) {
  switch (s) {
    case GameSource::Steam: return L"STEAM";
    case GameSource::Epic: return L"EPIC";
    case GameSource::Gog: return L"GOG";
    case GameSource::Xbox: return L"XBOX";
    case GameSource::BattleNet: return L"BATTLE.NET";
    case GameSource::Riot: return L"RIOT";
    case GameSource::Roblox: return L"ROBLOX";
    case GameSource::Added: return L"ADDED";
  }
  return L"";
}

std::wstring normalize_exe(std::wstring_view path) { return slashes(path); }

std::wstring game_key(std::wstring_view exe_path) {
  std::wstring e = normalize_exe(exe_path);
  const std::wstring_view n = file_name(e);
  return is_roblox(n) ? std::wstring(n) : e;
}

std::wstring normalize_dir(std::wstring_view path) {
  std::wstring o = slashes(path);
  if (o.empty()) return o;
  if (o.back() != L'\\') o += L'\\';
  return o;
}

std::vector<std::wstring> steam_library_paths(std::wstring_view vdf) {
  std::vector<std::wstring> out;
  size_t from = 0, end = 0, kp = 0;
  std::wstring v;
  while (from < vdf.size() && quoted_value(vdf, L"path", from, v, end, kp)) {
    std::wstring p = unescape(v);
    if (!p.empty()) out.push_back(normalize_dir(p) + L"steamapps\\common\\");
    from = end;
  }
  return out;
}

std::wstring epic_install_location(std::wstring_view item_json) {
  std::wstring v;
  size_t end = 0, kp = 0;
  if (!quoted_value(item_json, L"installlocation", 0, v, end, kp)) return {};
  std::wstring p = unescape(v);
  return p.empty() ? p : normalize_dir(p);
}

std::wstring riot_install_location(std::wstring_view yaml) {
  constexpr std::wstring_view kKey = L"product_install_full_path:";
  for (size_t i = 0; i < yaml.size();) {
    size_t eol = yaml.find(L'\n', i);
    if (eol == std::wstring_view::npos) eol = yaml.size();
    std::wstring_view line = yaml.substr(i, eol - i);
    i = eol + 1;
    if (line.substr(0, kKey.size()) != kKey) continue;
    line.remove_prefix(kKey.size());
    while (!line.empty() && (line.front() == L' ' || line.front() == L'\t')) line.remove_prefix(1);
    while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t'))
      line.remove_suffix(1);
    if (line.size() >= 2 && line.front() == L'"' && line.back() == L'"') line = line.substr(1, line.size() - 2);
    return line.empty() ? std::wstring() : normalize_dir(line);
  }
  return {};
}

namespace {
// The longest library folder that contains the normalised exe path, or null.
const LibraryFolder* match_folder(const GameRules& r, const std::wstring& e) {
  const LibraryFolder* best = nullptr;
  for (auto& f : r.folders)
    if (!f.path.empty() && e.size() > f.path.size() && starts_with(e, f.path) &&
        (!best || f.path.size() > best->path.size()))
      best = &f;
  return best;
}
}  // namespace

std::optional<GameSource> classify_game(const GameRules& r, std::wstring_view exe_path) {
  std::wstring e = normalize_exe(exe_path);
  if (e.empty()) return std::nullopt;
  if (is_launcher_name(file_name(e), e)) return std::nullopt;
  const std::wstring key = game_key(e);
  for (auto& a : r.added)
    if (game_key(a) == key) return GameSource::Added;
  for (auto& x : r.excluded)
    if (game_key(x) == key) return std::nullopt;
  if (is_roblox(file_name(e))) return GameSource::Roblox;
  const LibraryFolder* f = match_folder(r, e);
  if (!f) return std::nullopt;
  if (has_redist_segment(std::wstring_view(e).substr(f->path.size()))) return std::nullopt;
  return f->source;
}

std::wstring game_display_name(const GameRules& r, std::wstring_view exe_path) {
  std::wstring e = normalize_exe(exe_path);
  if (is_roblox(file_name(e))) return L"Roblox";
  std::wstring orig(exe_path);
  for (auto& c : orig)
    if (c == L'/') c = L'\\';
  auto stem = [&] {
    std::wstring n(file_name(orig));
    if (n.size() >= 4 && lower(n.substr(n.size() - 4)) == L".exe") n.resize(n.size() - 4);
    return n;
  };
  bool added = false;
  for (auto& a : r.added)
    if (normalize_exe(a) == e) added = true;
  if (!added) {
    if (const LibraryFolder* f = match_folder(r, e)) {
      size_t n = f->path.size();
      if (f->per_game) {
        size_t end = n - 1;  // the folder's trailing backslash
        size_t beg = orig.rfind(L'\\', end - 1);
        beg = beg == std::wstring::npos ? 0 : beg + 1;
        // A release channel folder (Riot's "VALORANT\live"): the game's name is the folder above it.
        const std::wstring seg = lower(orig.substr(beg, end - beg));
        if ((seg == L"live" || seg == L"pbe") && beg > 1) {
          end = beg - 1;
          const size_t up = orig.rfind(L'\\', end - 1);
          beg = up == std::wstring::npos ? 0 : up + 1;
        }
        if (end > beg) return orig.substr(beg, end - beg);
      } else {
        size_t j = orig.find(L'\\', n);
        if (j != std::wstring::npos) return orig.substr(n, j - n);
      }
    }
  }
  return stem();
}

std::wstring playing_game(const GameRules& r, const std::vector<RunningApp>& apps, uint32_t tracked) {
  const RunningApp* found = nullptr;
  for (const RunningApp& a : apps) {
    if ((found && a.pid != tracked) || !classify_game(r, a.path)) continue;
    found = &a;
    if (a.pid == tracked) break;
  }
  return found ? game_display_name(r, found->path) : std::wstring();
}

std::vector<std::wstring> parse_seen(std::wstring_view text) {
  std::vector<std::wstring> out, keys;
  size_t i = 0;
  while (i <= text.size()) {
    size_t j = text.find(L'\n', i);
    if (j == std::wstring_view::npos) j = text.size();
    auto line = text.substr(i, j - i);
    while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.remove_suffix(1);
    while (!line.empty() && line.front() == L' ') line.remove_prefix(1);
    if (!line.empty()) {
      std::wstring k = lower(line);
      bool dup = false;
      for (auto& x : keys)
        if (x == k) dup = true;
      if (!dup) {
        keys.push_back(k);
        out.emplace_back(line);
      }
    }
    i = j + 1;
  }
  return out;
}

}  // namespace javil
