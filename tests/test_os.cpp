#include "check.h"
#include "core/os.h"

TEST(supported_build) {
  CHECK(!javil::is_supported_build(10, 18363));  // Windows 10 1909
  CHECK(!javil::is_supported_build(10, 19040));
  CHECK(javil::is_supported_build(10, 19041));  // Windows 10 2004
  CHECK(javil::is_supported_build(10, 19045));  // Windows 10 22H2
  CHECK(javil::is_supported_build(10, 22000));
  CHECK(javil::is_supported_build(10, 22631));
  CHECK(!javil::is_supported_build(6, 30000));
}
