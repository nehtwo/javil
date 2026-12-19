#include "core/failure_log.h"

#include <string>
#include <vector>

#include "core/settings.h"

namespace javil {

namespace {
std::string utf8(std::wstring_view w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n > 0 ? n : 0), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

// The file's lines from its last half on (starting after a line break), or empty when it can't be read.
std::string last_half(HANDLE f, LARGE_INTEGER size) {
  std::string all(size_t(size.QuadPart), '\0');
  DWORD got = 0;
  SetFilePointer(f, 0, nullptr, FILE_BEGIN);
  if (!ReadFile(f, all.data(), DWORD(all.size()), &got, nullptr)) return {};
  all.resize(got);
  const size_t nl = all.find('\n', all.size() / 2);
  return nl == std::string::npos ? std::string() : all.substr(nl + 1);
}
}  // namespace

std::wstring failure_log_path() {
  std::wstring p = settings_path();
  const size_t slash = p.find_last_of(L'\\');
  return slash == std::wstring::npos ? std::wstring() : p.substr(0, slash + 1) + L"javil.log";
}

std::wstring failure_log_line(const SYSTEMTIME& t, std::wstring_view what) {
  wchar_t stamp[32];
  swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  return stamp + std::wstring(what);
}

bool append_log_line(const std::wstring& path, std::wstring_view line, size_t cap) {
  if (path.empty()) return false;
  // Several javil processes may log at once: each opens, writes and closes, sharing reads and writes.
  const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  bool ok = true;
  LARGE_INTEGER size{};
  if (GetFileSizeEx(f, &size) && size_t(size.QuadPart) >= cap) {
    const std::string keep = last_half(f, size);
    DWORD put = 0;
    SetFilePointer(f, 0, nullptr, FILE_BEGIN);
    ok = SetEndOfFile(f) && (keep.empty() || WriteFile(f, keep.data(), DWORD(keep.size()), &put, nullptr));
  }
  const std::string bytes = utf8(line) + "\r\n";
  DWORD put = 0;
  SetFilePointer(f, 0, nullptr, FILE_END);
  ok = ok && WriteFile(f, bytes.data(), DWORD(bytes.size()), &put, nullptr) && put == bytes.size();
  CloseHandle(f);
  return ok;
}

void log_failure(std::wstring_view what) {
  while (!what.empty() && (what.back() == L'\n' || what.back() == L'\r')) what.remove_suffix(1);
  SYSTEMTIME t{};
  GetLocalTime(&t);
  const std::wstring path = failure_log_path();
  if (const size_t slash = path.find_last_of(L'\\'); slash != std::wstring::npos)
    CreateDirectoryW(path.substr(0, slash).c_str(), nullptr);  // before Settings was ever saved
  append_log_line(path, failure_log_line(t, what));
}

}  // namespace javil
