#pragma once
// Starts the process that saves an edited clip and tells how far it is, also of one that an earlier Settings window started.
#include <windows.h>

#include <string>

#include "core/clip_edit.h"
#include "core/ipc.h"

namespace javil {

struct ExportNow {
  bool running = false;
  ExportPhase phase = kExportStarting;  // how it ended, once it does not run
  int permille = 0;
  ExportFailure failure = ExportFailure::None;
  std::wstring clip;  // the original
  std::wstring made;  // the new one, once it is done
};

class ExportWatch {
 public:
  ExportWatch() = default;
  ~ExportWatch();
  ExportWatch(const ExportWatch&) = delete;
  ExportWatch& operator=(const ExportWatch&) = delete;

  bool start(const ExportRequest& r);  // false: one runs already, or Windows would not
  void cancel() { cancel_ = true; }
  ExportNow look();

 private:
  bool running();
  HANDLE map_ = nullptr, process_ = nullptr;
  ExportState* state_ = nullptr;
  bool cancel_ = false;
};

}  // namespace javil
