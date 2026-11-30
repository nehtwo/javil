#pragma once
#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>

namespace javil {

std::wstring clip_filename(const SYSTEMTIME& t);
std::wstring unique_clip_path(const std::wstring& dir, const SYSTEMTIME& t,
                              const std::function<bool(const std::wstring&)>& exists);

std::wstring format_duration(int64_t ms);
std::wstring format_size(uint64_t bytes);

enum Warning : uint32_t {
  MicBlocked = 1,
  AppNotRunning = 2,
  StepDown = 4,
  Hdr = 8,
  DiskFull = 16,
  WindowClosed = 32,
  MonitorLost = 64,
  SaveDirFallback = 128,
  AudioFailed = 256,
  // Not a balloon line: the recorder failed before anything usable was saved (the tray shows RECORDING FAILED).
  RecorderFailed = 512,
};

struct SavedInfo {
  std::wstring path;
  int64_t duration_ms;
  uint64_t bytes;
  uint32_t warnings;
  int out_w, out_h, fps;
};

std::wstring saved_title();
std::wstring saved_body(const SavedInfo& info);
std::wstring failed_title();
std::wstring failed_body();

struct SaveDirChoice {
  std::wstring dir;
  bool fell_back;
};
SaveDirChoice choose_save_dir(const std::wstring& configured, const std::wstring& default_dir,
                              const std::function<bool(const std::wstring&)>& ensure_dir);

std::wstring default_save_dir();       // FOLDERID_Videos + \javil
bool ensure_dir(const std::wstring&);  // creates nested folders, verifies a temp file can be written

}  // namespace javil
