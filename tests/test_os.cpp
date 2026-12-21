#include "check.h"
#include "core/os.h"

TEST(supported_build) {
  CHECK(!javil::is_supported_build(10, 19045));  // older than Windows 11
  CHECK(!javil::is_supported_build(10, 21999));
  CHECK(javil::is_supported_build(10, 22000));  // the first Windows 11
  CHECK(javil::is_supported_build(10, 22631));
  CHECK(!javil::is_supported_build(6, 30000));
}
