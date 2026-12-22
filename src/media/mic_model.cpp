#include "media/mic_model.h"

#include <windows.h>

#include "core/failure_log.h"
#include "core/format.h"
#include "media/mic_dpdfnet.h"
#include "ui/gfx.h"
#include "ui/resource_ids.h"

namespace javil {

Denoiser load_mic_denoiser() {
  const void* data = nullptr;  // resources stay mapped as long as the process runs
  DWORD size = 0;
  if (load_rcdata(IDR_DPDFNET, data, size))
    if (Denoiser d = make_dpdfnet(data, size)) return d;
  log_failure(L"sound: this PC can't run the main noise filter, using the simpler one");
  return load_rcdata(IDR_RNNOISE, data, size) ? make_rnnoise(data, size) : Denoiser{};
}

}  // namespace javil
