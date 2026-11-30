#pragma once
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace javil_test {

struct Case {
  const char* name;
  void (*fn)();
};

inline std::vector<Case>& registry() {
  static std::vector<Case> r;
  return r;
}

inline int& failures() {
  static int n = 0;
  return n;
}

struct Registrar {
  Registrar(const char* name, void (*fn)()) { registry().push_back({name, fn}); }
};

inline std::string narrow(std::wstring_view w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}

template <class T>
std::string show(const T& v) {
  if constexpr (std::is_same_v<T, std::wstring> || std::is_same_v<T, std::wstring_view>) {
    return "\"" + narrow(v) + "\"";
  } else if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::string_view>) {
    return "\"" + std::string(v) + "\"";
  } else if constexpr (std::is_same_v<T, bool>) {
    return v ? "true" : "false";
  } else if constexpr (std::is_enum_v<T>) {
    return std::to_string((long long)v);
  } else if constexpr (std::is_arithmetic_v<T>) {
    return std::to_string(v);
  } else {
    return "<value>";
  }
}

inline void fail(const char* file, int line, const std::string& msg) {
  std::fprintf(stderr, "  FAIL %s:%d: %s\n", file, line, msg.c_str());
  ++failures();
}

template <class A, class B>
void check_eq(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line) {
  if (!(a == b)) {
    fail(file, line, std::string(ea) + " == " + eb + "  (" + show(a) + " vs " + show(b) + ")");
  }
}

// A unique path under %TEMP%\javil-tests\ (directory created, file not).
inline std::wstring tmp_path(const wchar_t* name) {
  wchar_t base[MAX_PATH];
  DWORD n = GetTempPathW(MAX_PATH, base);
  std::wstring dir(base, n);
  dir += L"javil-tests\\";
  CreateDirectoryW(dir.c_str(), nullptr);
  static unsigned counter = 0;
  return dir + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counter) + L"-" + name;
}

// Writes UTF-16LE text with a BOM.
inline void write_file(const std::wstring& path, std::wstring_view utf16_text) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    std::fprintf(stderr, "  write_file: cannot create %s\n", narrow(path).c_str());
    ++failures();
    return;
  }
  DWORD w;
  const wchar_t bom = 0xFEFF;
  WriteFile(h, &bom, sizeof bom, &w, nullptr);
  WriteFile(h, utf16_text.data(), (DWORD)(utf16_text.size() * sizeof(wchar_t)), &w, nullptr);
  CloseHandle(h);
}

}  // namespace javil_test

#define JAVIL_CAT2(a, b) a##b
#define JAVIL_CAT(a, b) JAVIL_CAT2(a, b)

#define TEST(name)                                                          \
  static void test_##name();                                                \
  static javil_test::Registrar JAVIL_CAT(reg_, name)(#name, &test_##name);  \
  static void test_##name()

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) javil_test::fail(__FILE__, __LINE__, #__VA_ARGS__);     \
  } while (0)

#define CHECK_EQ(a, b) javil_test::check_eq((a), (b), #a, #b, __FILE__, __LINE__)
