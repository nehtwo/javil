#include "core/replay_buffer.h"

#include <windows.h>
#include <shlobj.h>

#include <cwctype>

namespace javil {

bool is_ring_file(const std::wstring& name) {
  if (_wcsicmp(name.c_str(), L"header.bin") == 0 || _wcsicmp(name.c_str(), L"cut.mp4") == 0) return true;
  constexpr size_t kPrefix = 6, kSuffix = 4;  // "piece-", ".bin"
  if (name.size() <= kPrefix + kSuffix || _wcsnicmp(name.c_str(), L"piece-", kPrefix) != 0 ||
      _wcsicmp(name.c_str() + name.size() - kSuffix, L".bin") != 0)
    return false;
  for (size_t i = kPrefix; i < name.size() - kSuffix; ++i)
    if (!std::iswdigit(name[i])) return false;
  return true;
}

void empty_buffer(const std::wstring& dir) {
  if (dir.empty()) return;
  WIN32_FIND_DATAW fd;
  const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && is_ring_file(fd.cFileName))
      DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

std::wstring default_buffer_dir() {
  PWSTR raw = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw)) && raw) out = raw;
  CoTaskMemFree(raw);
  return out.empty() ? out : out + L"\\javil\\replay";
}

}  // namespace javil
