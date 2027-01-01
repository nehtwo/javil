#include "media/mf_start.h"

#include <mfapi.h>

#include <mutex>

namespace javil {

// The Media Feature Pack's DLLs (N editions lack them): checked before the first delay-loaded call, which would throw.
static bool mf_present() {
  static const bool present = [] {
    for (const wchar_t* dll : {L"mf.dll", L"mfplat.dll", L"mfreadwrite.dll"}) {
      const HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      if (!m) return false;
      FreeLibrary(m);
    }
    return true;
  }();
  return present;
}

// MFStartup on the first user, MFShutdown when the last one is done (until mf_hold).
static std::mutex g_mf_mu;
static int g_mf_users = 0;

HRESULT mf_acquire() {
  if (!mf_present()) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
  std::lock_guard lock(g_mf_mu);
  if (g_mf_users == 0) {
    const HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) return hr;
  }
  ++g_mf_users;
  return S_OK;
}

void mf_release() {
  std::lock_guard lock(g_mf_mu);
  if (g_mf_users > 0 && --g_mf_users == 0) MFShutdown();
}

HRESULT mf_hold() {
  static const HRESULT hr = mf_acquire();
  return hr;
}

}  // namespace javil
