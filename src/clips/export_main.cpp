#include "clips/export_main.h"

#include <windows.h>

#include <mferror.h>

#include <algorithm>

#include "clips/clip_export.h"
#include "clips/clip_reader.h"
#include "core/failure_log.h"
#include "core/ipc.h"
#include "core/session_files.h"
#include "media/mf_start.h"

namespace javil {
namespace {

constexpr int kTries = 4;  // to come out at the size asked for

bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

uint64_t file_bytes(const std::wstring& p) {
  WIN32_FILE_ATTRIBUTE_DATA f{};
  return GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &f) ? uint64_t(f.nFileSizeHigh) << 32 | f.nFileSizeLow : 0;
}

// The state that Settings reads. It works on without one when Windows gives none.
class Shared {
 public:
  Shared() : map_(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(ExportState), kExportStateName)) {
    if (map_) s_ = static_cast<ExportState*>(MapViewOfFile(map_, FILE_MAP_WRITE, 0, 0, sizeof(ExportState)));
    if (!s_) s_ = &own_;
  }
  ~Shared() {
    if (s_ != &own_) UnmapViewOfFile(s_);
    if (map_) CloseHandle(map_);
  }
  Shared(const Shared&) = delete;
  Shared& operator=(const Shared&) = delete;

  void begin(const std::wstring& clip) {  // the last one's may still be there
    phase(kExportStarting);
    InterlockedExchange(&s_->permille, 0);
    InterlockedExchange(&s_->cancel, 0);
    InterlockedExchange(&s_->failure, 0);
    wcsncpy_s(s_->clip, clip.c_str(), _TRUNCATE);
    s_->made[0] = 0;
    phase(kExportRunning);
  }
  void progress(int permille) { InterlockedExchange(&s_->permille, permille); }
  bool cancelled() { return InterlockedCompareExchange(&s_->cancel, 0, 0) != 0; }
  void done(const std::wstring& made) {
    wcsncpy_s(s_->made, made.c_str(), _TRUNCATE);
    phase(kExportDone);
  }
  void failed(ExportFailure f) {
    InterlockedExchange(&s_->failure, LONG(f));
    phase(kExportFailed);
  }
  void phase(ExportPhase p) { InterlockedExchange(&s_->phase, p); }

 private:
  HANDLE map_;
  ExportState* s_ = nullptr;
  ExportState own_{};
};

struct Outcome {
  ExportFailure failure = ExportFailure::None;
  bool cancelled = false;
  HRESULT hr = S_OK;
  const wchar_t* step = L"";
  std::wstring path;
  int64_t ms = 0;
  uint64_t bytes = 0;
  SaveTarget target;
  int tries = 0;
  bool hardware = false;
};

Outcome failed(ExportFailure f, const wchar_t* step, HRESULT hr = S_OK) {
  Outcome o;
  o.failure = f == ExportFailure::Other ? export_failure(hr) : f;
  o.hr = hr;
  o.step = step;
  return o;
}

Outcome save(const ExportRequest& r, Shared& shared) {
  const auto name = [&] {
    const std::wstring of_session = session_clip_name(r.clip, r.trim.from, exists);
    return of_session.empty() ? edit_name(r.clip, exists) : of_session;
  };
  const SessionHold hold(r.clip);  // for a clip it does nothing
  if (!exists(r.clip)) return failed(ExportFailure::Gone, L"no clip");
  ClipFacts f;
  if (const HRESULT hr = read_facts(r.clip, f); FAILED(hr)) return failed(ExportFailure::Other, L"reading the clip", hr);
  const Size whole{f.w, f.h};
  if (f.w < 2 || f.h < 2 || r.crop.l < 0 || r.crop.t < 0 || r.crop.r > f.w || r.crop.b > f.h || r.trim.from >= f.ms)
    return failed(ExportFailure::Other, L"the edit does not fit the clip", E_INVALIDARG);

  ClipEdit e;
  e.from_ms = r.trim.from;
  e.to_ms = r.trim.to ? std::min(r.trim.to, f.ms) : 0;
  e.crop = r.crop;
  e.on = r.on.empty() ? std::vector<bool>(f.tracks.size(), true) : r.on;
  e.strict = r.size != SaveSize::Original;
  e.separate = r.size != SaveSize::Share;  // one track there: every bit goes to the picture
  const int64_t ms = (e.to_ms ? e.to_ms : f.ms) - e.from_ms;
  const Size part = r.crop.w() > 0 ? Size{r.crop.w(), r.crop.h()} : whole;
  const ClipShape shape{whole, f.fps, f.ms, file_bytes(r.clip), int(f.tracks.size())};
  SaveTarget t = save_target(r.size, r.custom_bytes, shape, part, ms, sound_plan(f.tracks.size(), e.on, e.separate).count());
  const uint64_t asked = t.bytes;
  if (t.refused) return failed(ExportFailure::TooBig, L"too long for 20 MB");

  const size_t slash = r.clip.find_last_of(L"\\/");
  const std::wstring dir = slash == std::wstring::npos ? L"." : r.clip.substr(0, slash + 1);
  ULARGE_INTEGER room{};
  if (GetDiskFreeSpaceExW(dir.c_str(), &room, nullptr, nullptr) && !export_has_room(room.QuadPart, t.bytes))
    return failed(ExportFailure::NoSpace, L"no room");

  std::wstring to = name();
  CreateDirectoryW(to.substr(0, to.find_last_of(L"\\/") + 1).c_str(), nullptr);  // a session's game may have none yet
  const std::wstring temp = to + kEditPart;
  ExportResult made;
  int tries = 0;
  for (;;) {
    DeleteFileW(temp.c_str());  // a crash's leftover, or the last try
    shared.progress(0);
    e.size = t.size;
    e.fps = t.fps < f.fps ? t.fps : 0;
    e.video_bps = t.video_bps;
    e.sound_bps = t.sound_bps;
    made = export_clip(r.clip, temp, e, true, [&](int permille) { shared.progress(permille); }, [&] { return shared.cancelled(); });
    ++tries;
    if (made.hr == E_ABORT || (SUCCEEDED(made.hr) && shared.cancelled())) {
      DeleteFileW(temp.c_str());
      Outcome o;
      o.cancelled = true;
      return o;
    }
    if (FAILED(made.hr)) return failed(ExportFailure::Other, L"making the clip", made.hr);
    const auto again = r.size == SaveSize::Original ? std::nullopt
                       : save_again(t, made.bytes, r.size == SaveSize::Custom ? asked : 0);
    if (!again || (tries == kTries && r.size == SaveSize::Custom)) break;  // as near as it gets
    if (tries == kTries) {
      DeleteFileW(temp.c_str());
      return failed(ExportFailure::TooBig, L"still over 20 MB");
    }
    t = *again;
  }
  // A name taken meanwhile is never written over.
  while (!MoveFileExW(temp.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) {
    const DWORD err = GetLastError();
    if ((err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) && exists(to)) {
      to = name();
      continue;
    }
    DeleteFileW(temp.c_str());
    return failed(ExportFailure::Other, L"naming the clip", HRESULT_FROM_WIN32(err));
  }
  Outcome o;
  o.path = to;
  o.ms = ms;
  o.bytes = made.bytes;
  o.target = t;
  o.tries = tries;
  o.hardware = made.hardware;
  return o;
}

void tell_tray(const Outcome& o) {
  const HWND tray = FindWindowExW(HWND_MESSAGE, nullptr, kTrayClass, nullptr);
  const HWND self = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  if (tray && self) {
    RecordResultMsg m{};
    m.ok = o.failure == ExportFailure::None;
    m.warnings = uint32_t(o.failure);
    m.duration_ms = o.ms;
    m.bytes = o.bytes;
    m.out_w = o.target.size.w, m.out_h = o.target.size.h, m.fps = o.target.fps;
    if (o.path.size() < MAX_PATH) wcscpy_s(m.path, o.path.c_str());
    COPYDATASTRUCT cd{kCopyExported, sizeof m, &m};
    DWORD_PTR reply = 0;
    SendMessageTimeoutW(tray, WM_COPYDATA, reinterpret_cast<WPARAM>(self), reinterpret_cast<LPARAM>(&cd), SMTO_ABORTIFHUNG,
                        5000, &reply);
  }
  if (self) DestroyWindow(self);
}

}  // namespace

int run_export(const ExportRequest& r, bool quiet, std::wstring& line) {
  const HANDLE one = CreateMutexW(nullptr, TRUE, kExportMutexName);
  const bool busy = one && GetLastError() == ERROR_ALREADY_EXISTS;
  if (!one || busy) {
    if (one) CloseHandle(one);
    line = L"failed: another one is running";
    return 6;
  }
  SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);  // games and the replay come first
  Outcome o;
  {
    Shared shared;
    shared.begin(r.clip);
    if (const HRESULT hr = mf_acquire(); FAILED(hr)) {
      o = failed(hr == HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND) ? ExportFailure::NoMedia : ExportFailure::Other, L"Media Foundation", hr);
    } else {
      o = save(r, shared);
      mf_release();
    }
    if (o.cancelled) shared.phase(kExportCancelled);
    else if (o.failure != ExportFailure::None) shared.failed(o.failure);
    else shared.done(o.path);
  }
  CloseHandle(one);
  if (o.cancelled) {
    line = L"cancelled";
    return 4;
  }
  wchar_t text[160];
  if (o.failure != ExportFailure::None) {
    swprintf_s(text, L"%s, hr=0x%08lX", o.step, static_cast<unsigned long>(o.hr));
    line = std::wstring(L"failed: ") + text;
    if (!quiet) log_failure(std::wstring(L"saving an edited clip: ") + text);
  } else {
    swprintf_s(text, L" bytes=%llu ms=%lld out=%dx%d fps=%d tries=%d by=%s", o.bytes, o.ms, o.target.size.w, o.target.size.h,
               o.target.fps, o.tries, o.hardware ? L"card" : L"processor");
    line = L"saved=" + o.path + text;
  }
  if (!quiet) tell_tray(o);
  return o.failure == ExportFailure::None ? 0 : 3;
}

}  // namespace javil
