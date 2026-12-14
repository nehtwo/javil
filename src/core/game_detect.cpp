#include "core/game_detect.h"

#include <cwctype>

namespace javil {
namespace {

std::wstring lower(std::wstring_view s) {
  std::wstring o(s);
  for (auto& c : o) c = (wchar_t)towlower(c);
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
                                   L"javil.exe"};
  for (auto x : names)
    if (n == x) return true;
  if (starts_with(n, L"gamingservices")) return true;
  if (n == L"agent.exe" && full.find(L"\\battle.net\\") != std::wstring_view::npos) return true;
  return false;
}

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
    case GameSource::Added: return L"ADDED";
  }
  return L"";
}

std::wstring normalize_exe(std::wstring_view path) { return slashes(path); }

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

std::optional<GameSource> classify_game(const GameRules& r, std::wstring_view exe_path) {
  std::wstring e = normalize_exe(exe_path);
  if (e.empty()) return std::nullopt;
  if (is_launcher_name(file_name(e), e) || has_redist_segment(e)) return std::nullopt;
  for (auto& x : r.excluded)
    if (normalize_exe(x) == e) return std::nullopt;
  for (auto& a : r.added)
    if (normalize_exe(a) == e) return GameSource::Added;
  for (auto& f : r.folders)
    if (!f.path.empty() && e.size() > f.path.size() && starts_with(e, f.path)) return f.source;
  return std::nullopt;
}

std::wstring game_display_name(const GameRules& r, std::wstring_view exe_path) {
  std::wstring e = normalize_exe(exe_path);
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
    for (auto& f : r.folders) {
      if (f.path.empty() || e.size() <= f.path.size() || !starts_with(e, f.path)) continue;
      size_t j = orig.find(L'\\', f.path.size());
      if (j == std::wstring::npos) break;  // exe sits directly in the library root
      return orig.substr(f.path.size(), j - f.path.size());
    }
  }
  return stem();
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
