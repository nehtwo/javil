#include "core/os.h"

namespace javil {

bool is_supported_build(unsigned major, unsigned build) {
  return major > 10 || (major == 10 && build >= 22000);
}

}  // namespace javil
