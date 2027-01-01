#include "core/format.h"

#include <shlobj.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string_view>

namespace javil {

namespace {

std::wstring fmt(const wchar_t* f, ...) {
  wchar_t buf[128];
  va_list ap;
  va_start(ap, f);
  _vsnwprintf_s(buf, _TRUNCATE, f, ap);
  va_end(ap);
  return buf;
}

const wchar_t* warning_text(uint32_t bit) {
  switch (bit) {
    case MicBlocked: return L"Microphone blocked by Windows privacy settings. Recorded without it.";
    case AppNotRunning: return L"Chosen programs were not running. Recorded without their sound.";
    case Hdr: return L"HDR is on for this screen. Colours may look washed out.";
    case DiskFull: return L"Disk full. Saved what fit.";
    case WindowClosed: return L"Window closed. Recording stopped.";
    case MonitorLost: return L"Screen disconnected. Recording stopped.";
    case SaveDirFallback: return L"Save folder unavailable. Saved to Videos\\javil instead.";
    case AudioFailed: return L"Sound could not be recorded. Saved without it.";
    case MediaMissing: return L"Media Feature Pack is missing. Install it from Settings > Apps > Optional features.";
    case WriteFailed: return L"Encoder stopped. Saved what was recorded.";
    case GpuFailed: return L"Graphics capture is not available here. Update the graphics driver.";
    case SaveFailed: return L"Can't write to the save folder. Pick another in Settings.";
    case CameraBlocked: return L"Camera blocked by Windows privacy settings. Recorded without it.";
    case CameraFailed: return L"Camera not available. Recorded without it.";
    case MicFallback: return L"Chosen microphone not found. Recorded with the default.";
    case DrawingFailed: return L"Drawing could not be added to the recording.";
  }
  return L"";
}

constexpr uint32_t kLastWarning = DrawingFailed;
// What ended or prevented a recording; the other warnings only describe a saved clip.
constexpr uint32_t kFailureCauses = DiskFull | WindowClosed | MonitorLost | MediaMissing | WriteFailed | GpuFailed |
                                    SaveFailed;

}  // namespace

std::wstring join_path(const std::wstring& dir, const std::wstring& name) {
  if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') return dir + L"\\" + name;
  return dir + name;
}

std::wstring clip_filename(const SYSTEMTIME& t) {
  return fmt(L"javil_%04d-%02d-%02d_%02d-%02d-%02d.mp4", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

std::wstring replay_clip_filename(const SYSTEMTIME& t) {
  std::wstring name = clip_filename(t);
  return name.insert(name.size() - 4, L" replay");
}

std::wstring unique_file(const std::wstring& dir, const std::wstring& name,
                         const std::function<bool(const std::wstring&)>& exists) {
  std::wstring path = join_path(dir, name);
  if (!exists(path)) return path;
  const std::wstring stem = name.substr(0, name.size() - 4), ending = name.substr(stem.size());  // .mp4, .png, .gif
  for (int n = 2;; ++n) {
    path = join_path(dir, stem + L"_" + std::to_wstring(n) + ending);
    if (!exists(path)) return path;
  }
}

std::wstring unique_clip_path(const std::wstring& dir, const SYSTEMTIME& t,
                              const std::function<bool(const std::wstring&)>& exists) {
  return unique_file(dir, clip_filename(t), exists);
}

std::wstring unique_replay_clip_path(const std::wstring& dir, const SYSTEMTIME& t,
                                     const std::function<bool(const std::wstring&)>& exists) {
  return unique_file(dir, replay_clip_filename(t), exists);
}

std::wstring format_duration(int64_t ms) {
  if (ms < 0) ms = 0;
  int64_t s = ms / 1000;
  int64_t h = s / 3600, m = (s / 60) % 60, sec = s % 60;
  if (h > 0) return fmt(L"%lld:%02lld:%02lld", h, m, sec);
  return fmt(L"%02lld:%02lld", m, sec);
}

std::wstring format_size(uint64_t bytes) {
  constexpr uint64_t KiB = 1024, MiB = KiB * 1024, GiB = MiB * 1024;
  if (bytes < MiB) return std::to_wstring((bytes + KiB / 2) / KiB) + L" KB";
  if (bytes < GiB) return std::to_wstring((bytes + MiB / 2) / MiB) + L" MB";
  return fmt(L"%.1f GB", (double)bytes / (double)GiB);
}

std::wstring saved_title() { return L"CLIP SAVED"; }

std::wstring saved_body(const SavedInfo& info) {
  size_t slash = info.path.find_last_of(L"\\/");
  std::wstring name = slash == std::wstring::npos ? info.path : info.path.substr(slash + 1);
  std::wstring out = name + L" ... " + format_duration(info.duration_ms) + L" ... " + format_size(info.bytes);
  for (uint32_t bit = 1; bit <= kLastWarning; bit <<= 1) {
    if (!(info.warnings & bit) || bit == RecorderFailed) continue;
    out += L"\n";
    if (bit == StepDown) {
      out += L"Too big for this graphics card. Recorded at " + std::to_wstring(info.out_w) + L" × " +
             std::to_wstring(info.out_h) + L", " + std::to_wstring(info.fps) + L" fps.";
    } else {
      out += warning_text(bit);
    }
  }
  return clamp_balloon_body(out);
}

std::wstring failed_title() { return L"RECORDING FAILED"; }

std::wstring failed_body(uint32_t warnings) {
  std::wstring out;
  for (uint32_t bit = 1; bit <= kLastWarning; bit <<= 1) {
    if (!(warnings & bit & kFailureCauses)) continue;
    if (!out.empty()) out += L"\n";
    out += warning_text(bit);
  }
  if (out.empty()) out = L"Recorder stopped unexpectedly. Click for javil.log, which says why.";
  return clamp_balloon_body(out);
}

std::wstring failure_detail(long hr, uint32_t warnings) {
  wchar_t head[48];
  if (hr != 0)
    swprintf_s(head, L"hr=0x%08lX, warnings=0x%x", static_cast<unsigned long>(hr), warnings);
  else
    swprintf_s(head, L"warnings=0x%x", warnings);
  std::wstring out = head;
  const wchar_t* sep = L": ";
  for (uint32_t bit = 1; bit <= kLastWarning; bit <<= 1) {
    if (!(warnings & bit) || bit == RecorderFailed) continue;
    out += sep;
    out += warning_text(bit);
    sep = L"; ";
  }
  return out;
}

std::wstring clamp_balloon_body(const std::wstring& body, size_t max_chars) {
  if (body.size() <= max_chars) return body;
  constexpr std::wstring_view kMore = L"\n...";
  // Whole lines while they leave room for "\n...".
  size_t keep = 0;
  for (size_t nl = body.find(L'\n'); nl != std::wstring::npos && nl + kMore.size() <= max_chars;
       nl = body.find(L'\n', nl + 1))
    keep = nl;
  if (keep == 0) return body.substr(0, max_chars - 3) + L"...";  // the first line alone is too long
  return body.substr(0, keep) + std::wstring(kMore);
}

SaveDirChoice choose_save_dir(const std::wstring& configured, const std::wstring& default_dir,
                              const std::function<bool(const std::wstring&)>& ensure) {
  if (!configured.empty() && ensure(configured)) return {configured, false, true};
  return {default_dir, !configured.empty(), ensure(default_dir)};
}

std::wstring default_save_dir() {
  PWSTR videos = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &videos)) && videos) dir = videos;
  CoTaskMemFree(videos);
  if (dir.empty()) return L"javil";
  return join_path(dir, L"javil");
}

namespace {
constexpr size_t kMaxGameFolder = 64;
constexpr size_t kClipNameRoom = 48;  // "javil_YYYY-MM-DD_HH-MM-SS replay_<n>.mp4.part"

// Device names Windows keeps for itself, with any extension: CON, PRN, AUX, NUL, COM1-9, LPT1-9.
bool reserved_name(const std::wstring& stem) {
  for (const wchar_t* n : {L"CON", L"PRN", L"AUX", L"NUL"})
    if (_wcsicmp(stem.c_str(), n) == 0) return true;
  return stem.size() == 4 && stem[3] >= L'1' && stem[3] <= L'9' &&
         (_wcsnicmp(stem.c_str(), L"COM", 3) == 0 || _wcsnicmp(stem.c_str(), L"LPT", 3) == 0);
}
}  // namespace

std::wstring game_folder_name(std::wstring_view display_name) {
  std::wstring out;
  for (const wchar_t c : display_name)
    if (c >= 32 && std::wstring_view(L"<>:\"/\\|?*").find(c) == std::wstring_view::npos) out += c;
  out.erase(0, out.find_first_not_of(L' '));
  if (out.size() > kMaxGameFolder) {
    out.resize(kMaxGameFolder);
    if (IS_HIGH_SURROGATE(out.back())) out.pop_back();
  }
  while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();  // Windows drops these
  const size_t dot = std::min(out.find(L'.'), out.size());
  if (reserved_name(out.substr(0, dot))) out.insert(dot, 1, L'_');
  return out;
}

std::wstring clip_dir(const std::wstring& base, const std::wstring& folder,
                      const std::function<bool(const std::wstring&)>& ensure, bool* made) {
  if (made) *made = false;
  if (folder.empty()) return base;
  const std::wstring dir = join_path(base, folder);
  const bool there = GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES;  // a link too, even a broken one
  if (dir.size() + 1 + kClipNameRoom >= MAX_PATH || !ensure(dir)) return base;
  if (made) *made = !there;
  return dir;
}

bool ensure_dir(const std::wstring& dir) {
  if (dir.empty()) return false;
  int rc = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  if (rc != ERROR_SUCCESS && rc != ERROR_ALREADY_EXISTS && rc != ERROR_FILE_EXISTS) return false;
  DWORD attr = GetFileAttributesW(dir.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return false;
  std::wstring probe = join_path(dir, L".javil-write-test-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
  HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                         FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  CloseHandle(h);
  return true;
}

std::string base64_encode(const std::vector<uint8_t>& in) {
  static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  for (size_t i = 0; i < in.size(); i += 3) {
    const uint32_t n = (uint32_t(in[i]) << 16) | (i + 1 < in.size() ? uint32_t(in[i + 1]) << 8 : 0u) |
                       (i + 2 < in.size() ? uint32_t(in[i + 2]) : 0u);
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += i + 1 < in.size() ? kAlphabet[(n >> 6) & 63] : '=';
    out += i + 2 < in.size() ? kAlphabet[n & 63] : '=';
  }
  return out;
}

std::vector<std::wstring> wrap_words(const std::wstring& s, size_t cols) {
  if (cols == 0) cols = 1;
  std::vector<std::wstring> out;
  size_t at = 0;
  while (at < s.size()) {
    if (s.size() - at <= cols) {
      out.push_back(s.substr(at));
      break;
    }
    const size_t space = s.rfind(L' ', at + cols);  // the character after a full line may be the space
    if (space == std::wstring::npos || space <= at) {
      out.push_back(s.substr(at, cols));
      at += cols;
    } else {
      out.push_back(s.substr(at, space - at));
      at = space + 1;
    }
  }
  return out;
}

}  // namespace javil
