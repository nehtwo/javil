// Apps playing sound right now, for the settings window's app picker. Settings process only (COM STA).
// MMDevice and the session manager are reached through CoCreateInstance and IMMDevice::Activate, so javil.exe
// imports neither mmdevapi.dll nor audioses.dll and the tray never loads them.
#include <windows.h>

#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <iterator>
#include <string>
#include <vector>

#include "core/settings_model.h"
#include "settings_app/settings_window.h"

using Microsoft::WRL::ComPtr;

namespace javil {

std::vector<std::wstring> apps_playing_sound() {
  std::vector<std::wstring> paths;
  ComPtr<IMMDeviceEnumerator> devices;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))))
    return {};
  ComPtr<IMMDevice> speakers;
  if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &speakers))) return {};
  ComPtr<IAudioSessionManager2> manager;
  if (FAILED(speakers->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                reinterpret_cast<void**>(manager.GetAddressOf()))))
    return {};
  ComPtr<IAudioSessionEnumerator> sessions;
  if (FAILED(manager->GetSessionEnumerator(&sessions))) return {};
  int count = 0;
  if (FAILED(sessions->GetCount(&count))) return {};
  for (int i = 0; i < count; ++i) {
    ComPtr<IAudioSessionControl> control;
    if (FAILED(sessions->GetSession(i, &control))) continue;
    AudioSessionState state = AudioSessionStateInactive;
    if (FAILED(control->GetState(&state)) || state != AudioSessionStateActive) continue;
    ComPtr<IAudioSessionControl2> control2;
    if (FAILED(control.As(&control2))) continue;
    DWORD pid = 0;
    if (FAILED(control2->GetProcessId(&pid)) || pid == 0) continue;  // pid 0: the system sounds session
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) continue;
    wchar_t path[MAX_PATH * 4];
    DWORD size = DWORD(std::size(path));
    if (QueryFullProcessImageNameW(process, 0, path, &size)) paths.emplace_back(path, size);
    CloseHandle(process);
  }
  return normalize_exe_names(paths);
}

}  // namespace javil
