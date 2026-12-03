#include "media/audio_devices.h"

#include <wrl/client.h>

#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace javil {

namespace {

// PKEY_Device_FriendlyName, spelled out so no property-key library or header is needed.
constexpr PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}},
                                       14};

HRESULT enumerator(ComPtr<IMMDeviceEnumerator>& devices) {
  return CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices));
}

std::wstring friendly_name(IMMDevice* device) {
  ComPtr<IPropertyStore> props;
  std::wstring name;
  if (FAILED(device->OpenPropertyStore(STGM_READ, &props))) return name;
  PROPVARIANT pv;
  PropVariantInit(&pv);
  if (SUCCEEDED(props->GetValue(kFriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) name = pv.pwszVal;
  PropVariantClear(&pv);
  return name;
}

std::wstring device_id(IMMDevice* device) {
  LPWSTR id = nullptr;
  std::wstring s;
  if (SUCCEEDED(device->GetId(&id)) && id) s = id;
  CoTaskMemFree(id);
  return s;
}

// An active capture endpoint with this id, or null.
ComPtr<IMMDevice> active_capture(IMMDeviceEnumerator* devices, const std::wstring& id) {
  ComPtr<IMMDevice> device;
  ComPtr<IMMEndpoint> endpoint;
  DWORD state = 0;
  EDataFlow flow = eRender;
  if (FAILED(devices->GetDevice(id.c_str(), &device)) || FAILED(device->GetState(&state)) ||
      state != DEVICE_STATE_ACTIVE || FAILED(device.As(&endpoint)) || FAILED(endpoint->GetDataFlow(&flow)) ||
      flow != eCapture)
    return nullptr;
  return device;
}

}  // namespace

std::vector<AudioDevice> capture_devices() {
  std::vector<AudioDevice> list;
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<IMMDeviceCollection> all;
  UINT count = 0;
  if (FAILED(enumerator(devices)) || FAILED(devices->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &all)) ||
      FAILED(all->GetCount(&count)))
    return list;
  for (UINT i = 0; i < count; ++i) {
    ComPtr<IMMDevice> device;
    if (FAILED(all->Item(i, &device))) continue;
    AudioDevice d{device_id(device.Get()), friendly_name(device.Get())};
    if (!d.id.empty()) list.push_back(std::move(d));
  }
  std::stable_sort(list.begin(), list.end(), [](const AudioDevice& a, const AudioDevice& b) {
    return CompareStringOrdinal(a.name.c_str(), int(a.name.size()), b.name.c_str(), int(b.name.size()), TRUE) ==
           CSTR_LESS_THAN;
  });
  return list;
}

HRESULT open_capture_device(const std::wstring& id, IMMDevice** out, bool* fell_back) {
  *out = nullptr;
  if (fell_back) *fell_back = false;
  ComPtr<IMMDeviceEnumerator> devices;
  HRESULT hr = enumerator(devices);
  if (FAILED(hr)) return hr;
  if (!id.empty()) {
    if (ComPtr<IMMDevice> chosen = active_capture(devices.Get(), id)) {
      *out = chosen.Detach();
      return S_OK;
    }
    if (fell_back) *fell_back = true;  // unplugged, disabled or gone: the default stands in
  }
  return devices->GetDefaultAudioEndpoint(eCapture, eConsole, out);
}

}  // namespace javil
