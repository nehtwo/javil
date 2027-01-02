#include "core/replay_watch.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cwctype>

#include "core/clip_edit.h"
#include "core/format.h"
#include "core/game_detect.h"
#include "core/ipc.h"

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

bool tracked_game_dropped(const std::vector<std::wstring>& added, const std::vector<std::wstring>& excluded,
                          std::wstring_view exe, bool in_library) {
  const std::wstring e = normalize_exe(exe);
  for (const std::wstring& a : added)
    if (normalize_exe(a) == e) return false;
  for (const std::wstring& x : excluded)
    if (normalize_exe(x) == e) return true;
  return !in_library;
}

// The camera settings a replay reads (not camera_on_screen: replays never show the preview).
static bool replay_camera_differs(const Settings& a, const Settings& b) {
  return a.camera_device != b.camera_device || a.camera_w != b.camera_w || a.camera_h != b.camera_h ||
         a.camera_aspect != b.camera_aspect || a.camera_size != b.camera_size || a.camera_corner != b.camera_corner;
}

bool replay_settings_differ(const Settings& a, const Settings& b) {
  return a.replay_minutes != b.replay_minutes || a.replay_mic != b.replay_mic || a.replay_mode != b.replay_mode || a.sessions != b.sessions || a.fps != b.fps ||
         a.bitrate_mbps != b.bitrate_mbps || a.resolution != b.resolution || a.mic_device != b.mic_device ||
         a.save_dir != b.save_dir || a.separate_tracks != b.separate_tracks || a.replay_camera != b.replay_camera ||
         (a.replay_mic && a.noise_suppression != b.noise_suppression) ||
         (a.replay_camera && replay_camera_differs(a, b));
}

ReplayReload replay_reload(const Settings& old_s, const Settings& new_s, const Settings& spawn_s) {
  if (new_s.replay != old_s.replay) return ReplayReload::SettingChanged;
  if (new_s.replay_mode != old_s.replay_mode || replay_settings_differ(spawn_s, new_s))
    return ReplayReload::SettingsReloaded;
  return ReplayReload::None;
}

bool is_replay_part_name(std::wstring_view n) {
  // javil_YYYY-MM-DD_HH-MM-SS  (25 characters), then " replay", an optional "_<digits>", ".mp4.part".
  constexpr std::wstring_view kShape = L"javil_0000-00-00_00-00-00";
  if (n.size() < kShape.size()) return false;
  for (size_t i = 0; i < kShape.size(); ++i) {
    const wchar_t c = n[i], k = kShape[i];
    if (k == L'0' ? !(c >= L'0' && c <= L'9') : towlower(c) != k) return false;
  }
  std::wstring rest(n.substr(kShape.size()));
  for (auto& c : rest) c = wchar_t(towlower(c));
  constexpr std::wstring_view kTag = L" replay", kExt = L".mp4.part";
  if (rest.size() < kTag.size() + kExt.size() || rest.compare(0, kTag.size(), kTag) != 0 ||
      rest.compare(rest.size() - kExt.size(), kExt.size(), kExt) != 0)
    return false;
  const std::wstring_view bump = std::wstring_view(rest).substr(kTag.size(), rest.size() - kTag.size() - kExt.size());
  if (bump.empty()) return true;
  if (bump.size() < 2 || bump[0] != L'_') return false;
  for (size_t i = 1; i < bump.size(); ++i)
    if (bump[i] < L'0' || bump[i] > L'9') return false;
  return true;
}

static void delete_parts_in(const std::wstring& dir) {
  const HANDLE saving = OpenMutexW(SYNCHRONIZE, FALSE, kExportMutexName);  // an edited clip is being saved: not a leftover
  if (saving) CloseHandle(saving);
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileW((dir + L"\\*part").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        (is_replay_part_name(fd.cFileName) || (!saving && is_edit_part_name(fd.cFileName))))
      DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

void delete_replay_parts(const std::wstring& dir) {
  if (dir.empty()) return;
  delete_parts_in(dir);
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    const std::wstring_view name = fd.cFileName;
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        name != L"." && name != L"..")
      delete_parts_in(dir + L"\\" + fd.cFileName);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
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

uint64_t replay_save_limit_ms(int replay_minutes, uint64_t estimate_bytes) {
  const int m = replay_minutes < 1 ? 1 : replay_minutes > 60 ? 60 : replay_minutes;
  const uint64_t floor_ms = uint64_t(m) * 6000 + 30000;
  const uint64_t slow_drive_ms = estimate_bytes / 40000 * 3;  // 3 x bytes at 40 MB/s, in ms
  return std::min(std::max(floor_ms, slow_drive_ms), kSaveLimitMaxMs);
}

std::wstring replay_saved_title() { return L"REPLAY SAVED"; }

std::wstring no_replay_title() { return L"NO REPLAY RUNNING"; }

std::wstring no_replay_body(bool replay_on, bool nothing_buffered, bool desktop, bool blocked, bool paused,
                            bool nogpu) {
  if (nothing_buffered) return L"Nothing is buffered yet.";
  if (replay_on && desktop && paused) return L"Instant replay is paused while recording.";
  if (replay_on && desktop && nogpu) return L"Instant replay needs a GPU video encoder, and none is available.";
  if (replay_on && desktop && blocked) return L"Instant replay stopped. Change a setting or restart javil to try again.";
  if (replay_on && desktop) return L"Instant replay is starting.";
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

std::wstring session_stopped_title() { return L"SESSION STOPPED"; }

std::wstring session_stopped_body(uint32_t reason) {
  if (reason == 1) return L"It reached the space for sessions. Instant replay carries on.";
  if (reason == 2) return L"The drive is nearly full. Instant replay carries on.";
  return L"Its file can't be written. Instant replay carries on.";
}

}  // namespace javil
