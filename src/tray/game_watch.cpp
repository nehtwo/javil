#include "tray/game_watch.h"

#include <windows.h>

#include <algorithm>
#include <string_view>
#include <vector>

#include "recorder/recorder_main.h"  // enumerate_windows

namespace javil {
namespace {

// A small UTF-8 text file (libraryfolders.vdf, an Epic .item manifest); empty when missing or too big.
std::wstring read_utf8(const std::wstring& path) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return {};
  std::string bytes;
  LARGE_INTEGER size{};
  constexpr LONGLONG kMaxBytes = 1 << 20;
  if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart <= kMaxBytes) {
    bytes.resize(size_t(size.QuadPart));
    DWORD got = 0;
    if (!ReadFile(h, bytes.data(), DWORD(bytes.size()), &got, nullptr)) got = 0;
    bytes.resize(got);
  }
  CloseHandle(h);
  std::string_view v = bytes;
  if (v.size() >= 3 && v.substr(0, 3) == "\xEF\xBB\xBF") v.remove_prefix(3);
  if (v.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, v.data(), int(v.size()), nullptr, 0);
  if (n <= 0) return {};
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, v.data(), int(v.size()), w.data(), n);
  return w;
}

// A REG_SZ / REG_EXPAND_SZ value, or empty.
std::wstring reg_string(HKEY root, const std::wstring& sub, const wchar_t* name) {
  DWORD bytes = 0;
  constexpr DWORD kFlags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
  if (RegGetValueW(root, sub.c_str(), name, kFlags, nullptr, nullptr, &bytes) != ERROR_SUCCESS || bytes < 2 ||
      bytes > 64 * 1024)
    return {};
  std::wstring s(bytes / sizeof(wchar_t), L'\0');
  if (RegGetValueW(root, sub.c_str(), name, kFlags, nullptr, s.data(), &bytes) != ERROR_SUCCESS) return {};
  s.resize(wcsnlen(s.c_str(), s.size()));
  return s;
}

// The names of the subkeys of root\sub.
std::vector<std::wstring> reg_subkeys(HKEY root, const wchar_t* sub) {
  std::vector<std::wstring> out;
  HKEY k = nullptr;
  if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return out;
  for (DWORD i = 0;; ++i) {
    wchar_t name[256];
    DWORD len = 256;
    const LSTATUS r = RegEnumKeyExW(k, i, name, &len, nullptr, nullptr, nullptr, nullptr);
    if (r == ERROR_MORE_DATA) continue;  // a key name over 255 characters: not one of ours
    if (r != ERROR_SUCCESS) break;
    out.emplace_back(name, len);
  }
  RegCloseKey(k);
  return out;
}

// A per-game install folder; a drive root or a missing value would make everything below it a game.
void add_game_folder(GameRules& r, std::wstring_view path, GameSource src) {
  std::wstring d = normalize_dir(path);
  if (d.size() <= 3 || d.find(L'\\') == d.size() - 1) return;  // "", "c:\" or a bare name
  for (const LibraryFolder& f : r.folders)
    if (f.path == d) return;  // found twice (Riot's settings file and its uninstall entry)
  r.folders.push_back({std::move(d), src, true});
}

void add_steam(GameRules& r) {
  const std::wstring steam = reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
  if (steam.empty()) return;
  const std::wstring root = normalize_dir(steam);
  r.folders.push_back({root + L"steamapps\\common\\", GameSource::Steam, false});
  for (std::wstring& p : steam_library_paths(read_utf8(root + L"steamapps\\libraryfolders.vdf")))
    if (p != root + L"steamapps\\common\\") r.folders.push_back({std::move(p), GameSource::Steam, false});
}

void add_epic(GameRules& r) {
  wchar_t data[MAX_PATH];
  const DWORD n = GetEnvironmentVariableW(L"ProgramData", data, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return;
  const std::wstring dir = std::wstring(data, n) + L"\\Epic\\EpicGamesLauncher\\Data\\Manifests\\";
  WIN32_FIND_DATAW fd;
  const HANDLE f = FindFirstFileW((dir + L"*.item").c_str(), &fd);
  if (f == INVALID_HANDLE_VALUE) return;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    add_game_folder(r, epic_install_location(read_utf8(dir + fd.cFileName)), GameSource::Epic);
  } while (FindNextFileW(f, &fd));
  FindClose(f);
}

void add_gog(GameRules& r) {
  constexpr wchar_t kGames[] = L"SOFTWARE\\WOW6432Node\\GOG.com\\Games";
  for (const std::wstring& id : reg_subkeys(HKEY_LOCAL_MACHINE, kGames))
    add_game_folder(r, reg_string(HKEY_LOCAL_MACHINE, std::wstring(kGames) + L"\\" + id, L"path"), GameSource::Gog);
}

void add_xbox(GameRules& r) {
  const DWORD drives = GetLogicalDrives();
  for (int i = 0; i < 26; ++i) {
    if (!(drives & (1u << i))) continue;
    const std::wstring root = std::wstring(1, wchar_t(L'A' + i)) + L":\\";
    if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
    const DWORD a = GetFileAttributesW((root + L"XboxGames").c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))
      r.folders.push_back({normalize_dir(root + L"XboxGames"), GameSource::Xbox, false});
  }
}

void add_battle_net(GameRules& r) {
  for (const wchar_t* base : {L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
                              L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"}) {
    for (const std::wstring& id : reg_subkeys(HKEY_LOCAL_MACHINE, base)) {
      const std::wstring key = std::wstring(base) + L"\\" + id;
      if (reg_string(HKEY_LOCAL_MACHINE, key, L"Publisher") != L"Blizzard Entertainment") continue;
      if (_wcsicmp(reg_string(HKEY_LOCAL_MACHINE, key, L"DisplayName").c_str(), L"Battle.net") == 0)
        continue;  // the launcher's own folder holds no games
      add_game_folder(r, reg_string(HKEY_LOCAL_MACHINE, key, L"InstallLocation"), GameSource::BattleNet);
    }
  }
}

// Riot (League of Legends, VALORANT): each product's settings file under ProgramData\Riot Games\Metadata names its
// install folder; the uninstall entries ("Riot Game <product>", per user) are the fallback. The Riot Client's own
// folder holds no game.
void add_riot(GameRules& r) {
  wchar_t data[MAX_PATH];
  const DWORD n = GetEnvironmentVariableW(L"ProgramData", data, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    const std::wstring meta = std::wstring(data, n) + L"\\Riot Games\\Metadata\\";
    WIN32_FIND_DATAW fd;
    const HANDLE f = FindFirstFileW((meta + L"*").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
      do {
        const std::wstring product = fd.cFileName;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || product == L"." || product == L".." ||
            _wcsnicmp(product.c_str(), L"riot_client", 11) == 0)
          continue;
        const std::wstring yaml = meta + product + L"\\" + product + L".product_settings.yaml";
        add_game_folder(r, riot_install_location(read_utf8(yaml)), GameSource::Riot);
      } while (FindNextFileW(f, &fd));
      FindClose(f);
    }
  }
  constexpr wchar_t kUninstall[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
  for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
    for (const std::wstring& id : reg_subkeys(root, kUninstall)) {
      if (_wcsnicmp(id.c_str(), L"Riot Game ", 10) != 0 || _wcsnicmp(id.c_str() + 10, L"riot_client", 11) == 0)
        continue;
      add_game_folder(r, reg_string(root, std::wstring(kUninstall) + L"\\" + id, L"InstallLocation"), GameSource::Riot);
    }
  }
}

// The owners of the visible top-level windows, front to back, each once.
BOOL CALLBACK add_window_pid(HWND w, LPARAM out) {
  auto& pids = *reinterpret_cast<std::vector<DWORD>*>(out);
  DWORD pid = 0;
  if (IsWindowVisible(w)) GetWindowThreadProcessId(w, &pid);
  if (pid != 0 && pid != GetCurrentProcessId() && std::find(pids.begin(), pids.end(), pid) == pids.end()) pids.push_back(pid);
  return TRUE;
}

}  // namespace

GameRules build_game_rules(const Settings& s) {
  GameRules r;
  add_steam(r);
  add_epic(r);
  add_gog(r);
  add_xbox(r);
  add_battle_net(r);
  add_riot(r);
  r.added = s.replay_games;
  r.excluded = s.replay_excluded;
  return r;
}

std::wstring exe_path_of(uint32_t pid) {
  if (pid == 0) return {};
  // Only the image path, nothing more: no wider rights on a game's process (anti-cheat).
  const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return {};
  std::wstring path(32768, L'\0');
  DWORD len = DWORD(path.size());
  const bool ok = QueryFullProcessImageNameW(h, 0, path.data(), &len) != FALSE;
  CloseHandle(h);
  path.resize(ok ? len : 0);
  return path;
}

std::wstring game_of_process(const GameRules& rules, uint32_t pid) {
  const std::wstring path = exe_path_of(pid);
  return !path.empty() && classify_game(rules, path) ? game_display_name(rules, path) : std::wstring();
}

std::wstring game_at_point(const GameRules& rules, PointI p) {
  std::vector<WindowInfo> windows = enumerate_windows(nullptr);
  while (const std::optional<size_t> i = pick_window(p, windows)) {
    const std::wstring path = exe_path_of(windows[*i].pid);
    if (_wcsicmp(path.substr(path.find_last_of(L'\\') + 1).c_str(), L"javil.exe") != 0)
      return !path.empty() && classify_game(rules, path) ? game_display_name(rules, path) : std::wstring();
    windows[*i].own = true;  // another javil process: look at what is behind it
  }
  return {};
}

std::optional<FrontGame> poll_front(const GameRules& rules) {
  const HWND w = GetForegroundWindow();
  if (!w) return std::nullopt;
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  if (pid == 0 || pid == GetCurrentProcessId()) return std::nullopt;
  std::wstring path = exe_path_of(pid);
  if (path.empty() || !classify_game(rules, path)) return std::nullopt;
  FrontGame g;
  g.pid = pid;
  g.name = game_display_name(rules, path);
  g.path = std::move(path);
  return g;
}

std::wstring find_playing_game(const GameRules& rules, uint32_t tracked) {
  std::vector<DWORD> pids;
  EnumWindows(add_window_pid, reinterpret_cast<LPARAM>(&pids));
  std::vector<RunningApp> apps;
  for (DWORD pid : pids)
    if (std::wstring path = exe_path_of(pid); !path.empty()) apps.push_back({pid, std::move(path)});
  return playing_game(rules, apps, tracked);
}

}  // namespace javil
