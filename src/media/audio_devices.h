#pragma once
// Microphones: the active capture endpoints, and opening the chosen one (or the Windows default) for WASAPI.
// mmdevapi.dll is delay-loaded; COM must be initialized on the calling thread.
#include <windows.h>

#include <mmdeviceapi.h>

#include <string>
#include <vector>

namespace javil {

struct AudioDevice {
  std::wstring id, name;
};

std::vector<AudioDevice> capture_devices();  // active capture endpoints, by friendly name

// `id` if set and active, else the default capture endpoint; `fell_back` (may be null) true when a set id was not
// found.
HRESULT open_capture_device(const std::wstring& id, IMMDevice** out, bool* fell_back);

}  // namespace javil
