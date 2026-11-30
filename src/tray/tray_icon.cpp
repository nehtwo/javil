#include <cstring>
#include <vector>

#include "core/pixelart.h"
#include "tray/tray_app.h"

namespace javil {

HICON make_tray_icon(ThemeId theme, bool recording, UINT dpi) {
  int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
  if (size < 16) size = 16;
  std::vector<uint32_t> px = render_icon_pixels(size, theme, recording);

  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = size;
  bi.bmiHeader.biHeight = -size;  // top-down rows, matching render_icon_pixels
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP color = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!color) return nullptr;
  std::memcpy(bits, px.data(), px.size() * sizeof(uint32_t));
  HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);  // ignored: the colour bitmap has alpha

  ICONINFO ii{};
  ii.fIcon = TRUE;
  ii.hbmMask = mask;
  ii.hbmColor = color;
  HICON icon = mask ? CreateIconIndirect(&ii) : nullptr;
  if (mask) DeleteObject(mask);
  DeleteObject(color);
  return icon;
}

}  // namespace javil
