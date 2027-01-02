#include "clips/export_watch.h"

#include <algorithm>
#include <cwchar>

#include "tray/tray_app.h"

namespace javil {

ExportWatch::~ExportWatch() {
  if (state_) UnmapViewOfFile(state_);
  if (map_) CloseHandle(map_);
  if (process_) CloseHandle(process_);
}

bool ExportWatch::running() {
  if (process_) {
    if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT) return true;
    CloseHandle(process_);
    process_ = nullptr;
  }
  const HANDLE one = OpenMutexW(SYNCHRONIZE, FALSE, kExportMutexName);
  if (one) CloseHandle(one);
  return one != nullptr;
}

bool ExportWatch::start(const ExportRequest& r) {
  if (running()) return false;
  // Made here, so that the result is still there when the process is gone.
  if (!state_) {
    if (!map_) map_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(ExportState), kExportStateName);
    if (map_) state_ = static_cast<ExportState*>(MapViewOfFile(map_, FILE_MAP_WRITE, 0, 0, sizeof(ExportState)));
  }
  if (!state_) return false;
  cancel_ = false;
  InterlockedExchange(&state_->phase, kExportStarting);
  InterlockedExchange(&state_->permille, 0);
  wcsncpy_s(state_->clip, r.clip.c_str(), _TRUNCATE);
  const std::wstring exe = own_exe_path();
  std::wstring line = L"\"" + exe + L"\" " + export_arguments(r);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_FORCEOFFFEEDBACK;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
  CloseHandle(pi.hThread);
  process_ = pi.hProcess;
  return true;
}

ExportNow ExportWatch::look() {
  ExportNow n;
  n.running = running();  // before the rest, which is final once it is false
  if (!state_ && n.running) {
    if (!map_) map_ = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kExportStateName);
    if (map_) state_ = static_cast<ExportState*>(MapViewOfFile(map_, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(ExportState)));
  }
  if (!state_) return n;
  if (n.running && cancel_) InterlockedExchange(&state_->cancel, 1);  // again and again: one that starts clears it
  n.phase = ExportPhase(std::clamp<LONG>(InterlockedCompareExchange(&state_->phase, 0, 0), kExportStarting, kExportCancelled));
  n.permille = int(std::clamp<LONG>(InterlockedCompareExchange(&state_->permille, 0, 0), 0, 1000));
  n.failure = ExportFailure(InterlockedCompareExchange(&state_->failure, 0, 0));
  if (n.phase == kExportDone) n.made.assign(state_->made, wcsnlen(state_->made, kExportPath));
  n.clip.assign(state_->clip, wcsnlen(state_->clip, kExportPath));
  if (!n.running && n.phase <= kExportRunning) {  // it was killed
    n.phase = kExportFailed;
    n.failure = ExportFailure::Other;
  }
  return n;
}

}  // namespace javil
