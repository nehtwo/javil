#pragma once
// Starting Media Foundation. Its DLLs are delay-loaded and missing in N editions, so they are looked for first.
#include <windows.h>

namespace javil {

// Counted: every success needs one mf_release. HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND) without the DLLs.
HRESULT mf_acquire();
void mf_release();
// Started on the first call and kept until the process ends, for users whose threads or late callbacks may still be
// inside Media Foundation when they stop: MFShutdown never runs under them.
HRESULT mf_hold();

}  // namespace javil
