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
#include <utility>
#include <vector>

#include "core/pixelart.h"
#include "core/resolution.h"
#include "core/theme.h"

namespace javil {

// An RCDATA resource embedded in javil.exe; false when it is missing or empty.
bool load_rcdata(int id, const void*& data, DWORD& size);

enum class Face { Plex, Pixel };  // IBM Plex Mono; Departure Mono (Settings), whose native size is 11 px

struct TextStyle {
  enum Align { Left, Center, Right };
  float size_px = 14;
  bool bold = false;
  Align align = Left;
  bool wrap = false;  // word-wrap inside the rect (lines centred vertically as a block)
  Face face = Face::Plex;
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
  void shade(RectI r, Rgb c, float opacity);  // over what is there
  void frame(RectI r, Rgb c, int px);
  // Each dot x dot cell, counted from r's top-left, is `light` when dither_is_light(cx, cy, brightness).
  void dither_fill(RectI r, Rgb dark, Rgb light, float brightness, int dot);
  void text(std::wstring_view s, RectI r, Rgb c, TextStyle st);
  Size measure(std::wstring_view s, TextStyle st);
  // Size of `s` word-wrapped to `max_w` px.
  Size measure_wrapped(std::wstring_view s, TextStyle st, int max_w);
  void pixel_text(std::string_view s, int x, int y, int scale, Rgb c);
  void pixel_art(const char* const* rows, int n, int x, int y, int scale, const Palette& p);
  // A cols x rows grid of cells stretched over `dst` (nearest neighbour): `on` where cells[i] is nonzero, else `off`.
  // The bitmap for `slot` is kept until the arguments change, so repainting the same grid is a single draw call.
  void cell_grid(int slot, RectI dst, int cols, int rows, const std::vector<uint8_t>& cells, Rgb off, Rgb on);
  // A w x h premultiplied-BGRA image (0 = transparent) drawn at (x, y), each pixel `scale` px square, nearest
  // neighbour. The bitmap for `slot` is kept until `px` changes, so a still image costs one draw call.
  void pixels(int slot, int w, int h, const std::vector<uint32_t>& px, float x, float y, float scale);
  // The `src` part of a w x h top-down BGRA frame (alpha ignored) drawn into `dst` with linear filtering. Slots are
  // their own, apart from pixels()'. The slot's bitmap is reused and updated with CopyFromMemory while its size stays
  // the same. `id`, unless 0, names the picture: the slot's own is drawn again without a copy.
  void video_frame(int slot, int w, int h, const std::vector<uint32_t>& px, RectI src, RectI dst, uint64_t id = 0);
  // `c` on the dot x dot cells of r where dither_is_light(cell, coverage), cells counted from the target's (0, 0);
  // the other cells are left as they are.
  void dither_cover(RectI r, Rgb c, float coverage, int dot);
  // A w x h premultiplied-BGRA image repeated over r, counted from the target's (0, 0). One is kept, until `px` changes.
  void tile(RectI r, int w, int h, const std::vector<uint32_t>& px);
  // Everything drawn next is scaled by `s` about (fx, fy), and (fx, fy) lands on (tx, ty). Until reset_transform.
  void set_transform(float s, float fx, float fy, float tx, float ty);
  void reset_transform();
  bool save_png(const std::wstring& path);  // WIC target only; call after end()
  // WIC target only, after end(): the image as top-down premultiplied BGRA rows.
  bool read_pixels(std::vector<uint32_t>& out) const;

  // For drawing Gfx has no call for (the screenshot editor's annotations). Valid between init and the next resize.
  ID2D1RenderTarget* target() const { return rt_.Get(); }
  static ID2D1Factory* d2d();
  static IDWriteFactory5* dwrite();
  static IWICImagingFactory* wic();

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
  bool pixel_line(std::wstring_view s, RectI r, Rgb c, const TextStyle& st);

  HWND hwnd_ = nullptr;
  UINT w_ = 0, h_ = 0;
  float scale_ = 1.0f;
  bool aliased_text_ = false;
  Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt_;
  Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> hwnd_rt_;
  Microsoft::WRL::ComPtr<IWICBitmap> wic_bitmap_;
  Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
  Microsoft::WRL::ComPtr<ID2D1BitmapBrush> tile_brush_;
  std::vector<uint32_t> tile_px_;
  Microsoft::WRL::ComPtr<IDWriteRenderingParams> aliased_params_;
  std::map<unsigned long long, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formats_;
  std::map<std::pair<std::wstring, float>, Microsoft::WRL::ComPtr<ID2D1PathGeometry>> pixel_lines_;  // null: other font
  std::map<DitherKey, Microsoft::WRL::ComPtr<ID2D1BitmapBrush>> dither_brushes_;
  std::map<DitherKey, Microsoft::WRL::ComPtr<ID2D1BitmapBrush>> cover_brushes_;  // light = transparent
  struct PixelSlot {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    std::vector<uint32_t> px;
    int w = 0, h = 0;
  };
  std::map<int, PixelSlot> slots_;
  struct VideoSlot {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    int w = 0, h = 0;
    uint64_t id = 0;
  };
  std::map<int, VideoSlot> video_slots_;
  struct CellGrid {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    std::vector<uint8_t> cells;
    int cols = 0, rows = 0;
    Rgb off{}, on{};
  };
  std::map<int, CellGrid> grids_;
  std::vector<uint32_t> grid_px_;  // kept: a big one is slow to come by for every frame
};

}  // namespace javil
