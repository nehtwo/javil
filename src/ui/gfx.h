#pragma once
// Direct2D/DirectWrite painter used by the settings window, overlay and control bar.
// Child processes only: the tray process never includes or calls this (d2d1/dwrite are delay-loaded).
//
// COM contract: Gfx never initialises COM. The process entry point owns it and must have initialised COM on the
// calling thread before the first Gfx use, and every Gfx call must come from the thread that created the target.
//  - settings process: STA (CoInitializeEx apartment-threaded; it needs IFileOpenDialog).
//  - recorder process: STA (CoInitializeEx apartment-threaded, in run_recorder) on its UI thread before any Gfx.
//  - --render-test: STA, initialised in main.cpp.
#include <windows.h>

#include <d2d1.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/pixelart.h"
#include "core/resolution.h"
#include "core/theme.h"

namespace javil {

// An RCDATA resource embedded in javil.exe; false when it is missing or empty.
bool load_rcdata(int id, const void*& data, DWORD& size);

struct TextStyle {
  enum Align { Left, Center, Right };
  float size_px = 14;
  bool bold = false;
  Align align = Left;
};

class Gfx {
 public:
  Gfx();
  ~Gfx();
  Gfx(const Gfx&) = delete;
  Gfx& operator=(const Gfx&) = delete;

  bool init_hwnd(HWND hwnd);
  bool init_wic(UINT w, UINT h);

  // All public coordinates are physical pixels; callers multiply design px by the scale themselves.
  void set_scale(float s) { scale_ = s; }
  float scale() const { return scale_; }
  // Aliased text renders with no blended pixels (used by the palette check); otherwise grayscale AA.
  void set_aliased_text(bool on);

  void begin();
  HRESULT end();
  void resize(UINT w, UINT h);

  void fill(RectI r, Rgb c);
  void frame(RectI r, Rgb c, int px);
  // Each dot x dot cell, counted from r's top-left, is `light` when dither_is_light(cx, cy, brightness).
  void dither_fill(RectI r, Rgb dark, Rgb light, float brightness, int dot);
  void text(std::wstring_view s, RectI r, Rgb c, TextStyle st);
  Size measure(std::wstring_view s, TextStyle st);
  void pixel_text(std::string_view s, int x, int y, int scale, Rgb c);
  void pixel_art(const char* const* rows, int n, int x, int y, int scale, const Palette& p);
  // A cols x rows grid of dot x dot cells from (x, y): `on` where cells[i] is nonzero, else `off`. The bitmap is
  // kept until the arguments change, so repainting the same grid is a single draw call.
  void cell_grid(int x, int y, int dot, int cols, int rows, const std::vector<uint8_t>& cells, Rgb off, Rgb on);
  bool save_png(const std::wstring& path);  // WIC target only; call after end()

 private:
  struct DitherKey {
    Rgb dark, light;
    float brightness;
    int dot;
    bool operator<(const DitherKey& o) const;
  };

  bool create_target();
  void set_color(Rgb c);
  IDWriteTextFormat* format_for(const TextStyle& st);
  void apply_text_mode();

  HWND hwnd_ = nullptr;
  UINT w_ = 0, h_ = 0;
  float scale_ = 1.0f;
  bool aliased_text_ = false;
  Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt_;
  Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> hwnd_rt_;
  Microsoft::WRL::ComPtr<IWICBitmap> wic_bitmap_;
  Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
  Microsoft::WRL::ComPtr<IDWriteRenderingParams> aliased_params_;
  std::map<unsigned long long, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formats_;
  std::map<DitherKey, Microsoft::WRL::ComPtr<ID2D1BitmapBrush>> dither_brushes_;
  struct CellGrid {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    std::vector<uint8_t> cells;
    int cols = 0, rows = 0;
    Rgb off{}, on{};
  } grid_;
};

}  // namespace javil
