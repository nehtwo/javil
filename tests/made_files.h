#pragma once
// Made-up files for the tests that look through folders.
#include <windows.h>

#include <cstdint>
#include <string>

#include "check.h"

namespace javil_test {

// Writes a small file, last changed `age_s` seconds ago.
inline void put(const std::wstring& path, int age_s = 60) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  DWORD n = 0;
  WriteFile(h, "clip", 4, &n, nullptr);
  FILETIME t;
  GetSystemTimeAsFileTime(&t);
  ULARGE_INTEGER u{{t.dwLowDateTime, t.dwHighDateTime}};
  u.QuadPart -= uint64_t(age_s) * 10'000'000;
  t = {u.LowPart, u.HighPart};
  SetFileTime(h, nullptr, nullptr, &t);
  CloseHandle(h);
}
struct Folder {  // a new one, removed with everything in it
  std::wstring dir;
  explicit Folder(const wchar_t* name) : dir(javil_test::tmp_path(name)) { CreateDirectoryW(dir.c_str(), nullptr); }
  ~Folder() { empty(dir); }
  static void empty(const std::wstring& d) {
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      do {
        const std::wstring name = fd.cFileName, path = d + L"\\" + name;
        if (name == L"." || name == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(path.c_str());
        else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) empty(path);
        else DeleteFileW(path.c_str());
      } while (FindNextFileW(h, &fd));
      FindClose(h);
    }
    RemoveDirectoryW(d.c_str());
  }
};

}  // namespace javil_test
