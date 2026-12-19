#include <windows.h>

#include <fstream>
#include <sstream>
#include <string>

#include "check.h"
#include "core/failure_log.h"

using namespace javil;

namespace {
std::wstring temp_log(const wchar_t* name) {
  wchar_t dir[MAX_PATH];
  GetTempPathW(MAX_PATH, dir);
  std::wstring p = std::wstring(dir) + name;
  DeleteFileW(p.c_str());
  return p;
}
std::string read_all(const std::wstring& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
}  // namespace

TEST(failure_log_line_format) {
  SYSTEMTIME t{};
  t.wYear = 2026;
  t.wMonth = 12;
  t.wDay = 9;
  t.wHour = 8;
  t.wMinute = 4;
  t.wSecond = 5;
  CHECK(failure_log_line(t, L"picker: could not open") == L"2026-12-09 08:04:05 picker: could not open");
}

TEST(failure_log_appends_utf8_lines) {
  const std::wstring p = temp_log(L"javil-test-failure-a.log");
  CHECK(append_log_line(p, L"one"));
  CHECK(append_log_line(p, L"tw\u00f6"));
  CHECK(read_all(p) == "one\r\ntw\xc3\xb6\r\n");
  DeleteFileW(p.c_str());
}

TEST(failure_log_drops_older_half_past_cap) {
  const std::wstring p = temp_log(L"javil-test-failure-b.log");
  for (int i = 0; i < 10; ++i) CHECK(append_log_line(p, L"line " + std::to_wstring(i), 40));
  const std::string s = read_all(p);
  CHECK(s.size() <= 40 + 8);
  CHECK(s.find("line 9\r\n") != std::string::npos);
  CHECK(s.find("line 0") == std::string::npos);
  CHECK(s.substr(0, 5) == "line ");  // whole lines only
  DeleteFileW(p.c_str());
}

TEST(failure_log_unwritable_path) {
  CHECK(!append_log_line(L"Z:\\no\\such\\folder\\javil.log", L"x"));
}
