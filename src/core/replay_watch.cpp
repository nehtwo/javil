#include "core/replay_watch.h"

#include <windows.h>
#include <shlobj.h>

#include "core/format.h"
#include "core/game_detect.h"

namespace javil {

std::wstring decode_seen_text(std::string_view bytes) {
  if (bytes.size() >= 2 && uint8_t(bytes[0]) == 0xFF && uint8_t(bytes[1]) == 0xFE) {
    std::wstring w((bytes.size() - 2) / 2, L'\0');
    for (size_t i = 0; i < w.size(); ++i)
      w[i] = wchar_t(uint8_t(bytes[2 + 2 * i]) | (uint8_t(bytes[3 + 2 * i]) << 8));
    return w;
  }
  if (bytes.size() >= 3 && uint8_t(bytes[0]) == 0xEF && uint8_t(bytes[1]) == 0xBB && uint8_t(bytes[2]) == 0xBF)
    bytes.remove_prefix(3);
  if (bytes.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
  if (n <= 0) return {};
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), w.data(), n);
  return w;
}

std::string seen_line(std::wstring_view exe_path) {
  std::string s;
  if (!exe_path.empty()) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, exe_path.data(), int(exe_path.size()), nullptr, 0, nullptr, nullptr);
    if (n > 0) {
      s.resize(size_t(n));
      WideCharToMultiByte(CP_UTF8, 0, exe_path.data(), int(exe_path.size()), s.data(), n, nullptr, nullptr);
    }
  }
  return s + "\r\n";
}

SeenGames::SeenGames(std::wstring_view file_text) {
  for (const std::wstring& p : parse_seen(file_text)) add(p);
}

bool SeenGames::add(std::wstring_view exe_path) {
  std::wstring k = normalize_exe(exe_path);
  if (k.empty()) return false;
  for (const std::wstring& x : keys_)
    if (x == k) return false;
  keys_.push_back(std::move(k));
  return true;
}

SeenGames load_seen(const std::wstring& file) {
  const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return {};
  std::string bytes;
  LARGE_INTEGER size{};
  constexpr LONGLONG kMaxBytes = 4 << 20;  // a list of paths; anything bigger is not ours
  if (GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart <= kMaxBytes) {
    bytes.resize(size_t(size.QuadPart));
    DWORD got = 0;
    if (!ReadFile(h, bytes.data(), DWORD(bytes.size()), &got, nullptr)) got = 0;
    bytes.resize(got);
  }
  CloseHandle(h);
  return SeenGames(decode_seen_text(bytes));
}

bool append_seen(const std::wstring& file, std::wstring_view exe_path) {
  if (file.empty() || exe_path.empty()) return false;
  const size_t slash = file.find_last_of(L'\\');
  if (slash != std::wstring::npos && slash > 0) CreateDirectoryW(file.substr(0, slash).c_str(), nullptr);  // %APPDATA%\javil
  const HANDLE h = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  const std::string line = seen_line(exe_path);
  DWORD wrote = 0;
  const bool ok = WriteFile(h, line.data(), DWORD(line.size()), &wrote, nullptr) && wrote == line.size();
  CloseHandle(h);
  return ok;
}

std::wstring replay_seen_path() {
  PWSTR raw = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &raw)) && raw) out = raw;
  CoTaskMemFree(raw);
  return out.empty() ? out : out + L"\\javil\\replay_seen.txt";
}

PollStep FrontEdge::step(uint32_t tracked_pid, uint32_t front_pid) {
  if (front_pid != 0 && (tracked_pid == 0 || tracked_pid == front_pid)) {
    game_in_front = true;
    return PollStep::Front;
  }
  if (game_in_front) {
    game_in_front = false;
    return PollStep::LeftFront;
  }
  return PollStep::None;
}

bool rules_rebuild_due(uint64_t now_ms, uint64_t built_ms) {
  return now_ms < built_ms || now_ms - built_ms >= kRulesRebuildMs;
}

uint64_t quit_wait_ms(bool save_in_flight, int replay_minutes) {
  if (!save_in_flight) return kQuitWaitMs;
  const int m = replay_minutes < 1 ? 1 : replay_minutes > 60 ? 60 : replay_minutes;
  return uint64_t(m) * 1500 + kQuitWaitMs;
}

std::wstring replay_saved_title() { return L"REPLAY SAVED"; }

std::wstring no_replay_title() { return L"NO REPLAY RUNNING"; }

std::wstring no_replay_body(bool replay_on) {
  return replay_on ? L"No game is being recorded right now." : L"Instant replay is off. Turn it on in Settings.";
}

std::wstring replay_failed_title(uint32_t warnings) {
  return (warnings & DiskFull) ? L"NOT ENOUGH DISK SPACE" : L"REPLAY NOT SAVED";
}

std::wstring replay_failed_body(uint32_t warnings) {
  if (warnings & DiskFull) return L"Free some space on the save folder's drive. The replay carries on.";
  if (warnings & SaveFailed) return L"Can't write to the save folder. Pick another in Settings.";
  return L"The replay could not be saved. Try again.";
}

}  // namespace javil
