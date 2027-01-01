#pragma once
// Made-up PNG and GIF files for the tests.
#include <windows.h>

#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "check.h"

namespace javil_test {

struct Com {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~Com() {
    if (SUCCEEDED(hr)) CoUninitialize();
  }
};
inline void write(const std::wstring& path, const std::vector<uint8_t>& bytes) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  DWORD n = 0;
  CHECK(WriteFile(h, bytes.data(), DWORD(bytes.size()), &n, nullptr));
  CloseHandle(h);
}
// A PNG of one colour, as javil writes them: 24 bits.
inline void png(const std::wstring& path, UINT w, UINT h) {
  Microsoft::WRL::ComPtr<IWICImagingFactory> f;
  Microsoft::WRL::ComPtr<IWICStream> s;
  Microsoft::WRL::ComPtr<IWICBitmapEncoder> e;
  Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> p;
  CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))));
  CHECK(SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(path.c_str(), GENERIC_WRITE)));
  CHECK(SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) && SUCCEEDED(e->Initialize(s.Get(), WICBitmapEncoderNoCache)));
  CHECK(SUCCEEDED(e->CreateNewFrame(&p, nullptr)) && SUCCEEDED(p->Initialize(nullptr)) && SUCCEEDED(p->SetSize(w, h)));
  WICPixelFormatGUID bgr = GUID_WICPixelFormat24bppBGR;
  CHECK(SUCCEEDED(p->SetPixelFormat(&bgr)));
  const UINT row = (w * 3 + 3) / 4 * 4;
  std::vector<BYTE> px(size_t(row) * h);
  for (UINT y = 0; y < h; ++y)
    for (UINT x = 0; x < w; ++x) px[size_t(y) * row + x * 3] = 200, px[size_t(y) * row + x * 3 + 2] = 50;
  CHECK(SUCCEEDED(p->WritePixels(h, row, UINT(px.size()), px.data())) && SUCCEEDED(p->Commit()) && SUCCEEDED(e->Commit()));
}
inline std::vector<uint8_t> bytes_of(const std::wstring& path) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  std::vector<uint8_t> v(GetFileSize(h, nullptr));
  DWORD n = 0;
  CHECK(ReadFile(h, v.data(), DWORD(v.size()), &n, nullptr));
  CloseHandle(h);
  return v;
}

// A 2 x 1 GIF of two pictures: red and green for 50 hundredths; then only the right one turns blue, for 0.
inline const std::vector<uint8_t> kGif{
    'G', 'I', 'F', '8', '9', 'a', 2, 0, 1, 0, 0x81, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0,  // red green blue black
    0x21, 0xF9, 4, 4, 50, 0, 0, 0, 0x2C, 0, 0, 0, 0, 2, 0, 1, 0, 0, 2, 2, 0x44, 0x0A, 0,
    0x21, 0xF9, 4, 4, 0, 0, 0, 0, 0x2C, 1, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x54, 0x01, 0, 0x3B};

}  // namespace javil_test
