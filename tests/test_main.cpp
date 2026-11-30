#include <cstdio>
#include <cstring>

#include "check.h"

// Usage: javil_tests.exe [filter]  (runs tests whose name contains filter)
int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int ran = 0;
  for (const auto& c : javil_test::registry()) {
    if (filter && !std::strstr(c.name, filter)) continue;
    int before = javil_test::failures();
    c.fn();
    ++ran;
    std::printf("%s %s\n", javil_test::failures() == before ? "ok  " : "FAIL", c.name);
  }
  if (ran == 0) {
    std::fprintf(stderr, "no tests matched\n");
    return 2;
  }
  std::printf("%d test(s), %d failure(s)\n", ran, javil_test::failures());
  return javil_test::failures() ? 1 : 0;
}
