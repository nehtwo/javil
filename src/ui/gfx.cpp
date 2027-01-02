#include "ui/gfx.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <vector>

#include "core/dither.h"
#include "ui/resource_ids.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

constexpr wchar_t kPixelFamily[] = L"Departure Mono";

// Process-wide factories and the embedded fonts (Plex Mono, Departure Mono), created on first use (never at start-up).
struct Shared {
  ComPtr<ID2D1Factory> d2d;
  ComPtr<IDWriteFactory5> dwrite;
  ComPtr<IDWriteInMemoryFontFileLoader> loader;
  ComPtr<IDWriteFontCollection1> fonts;
  ComPtr<IDWriteFontFace> pixel_face;
  ComPtr<IWICImagingFactory> wic;
  bool ok = false;
};

bool build_fonts(Shared& s) {
  if (FAILED(s.dwrite->CreateInMemoryFontFileLoader(&s.loader))) return false;
  if (FAILED(s.dwrite->RegisterFontFileLoader(s.loader.Get()))) return false;
  ComPtr<IDWriteFontSetBuilder1> builder;
  if (FAILED(s.dwrite->CreateFontSetBuilder(&builder))) return false;
  for (int id : {IDR_FONT_REGULAR, IDR_FONT_BOLD, IDR_FONT_PIXEL}) {
    const void* data = nullptr;
    DWORD size = 0;
    if (!load_rcdata(id, data, size)) return false;
    ComPtr<IDWriteFontFile> file;
    if (FAILED(s.loader->CreateInMemoryFontFileReference(s.dwrite.Get(), data, size, nullptr, &file))) return false;
    if (FAILED(builder->AddFontFile(file.Get()))) return false;
  }
  ComPtr<IDWriteFontSet> set;
  if (FAILED(builder->CreateFontSet(&set))) return false;
  if (FAILED(s.dwrite->CreateFontCollectionFromFontSet(set.Get(), &s.fonts))) return false;
  UINT32 index = 0;
  BOOL found = FALSE;
  ComPtr<IDWriteFontFamily> family;
  ComPtr<IDWriteFont> font;
  if (FAILED(s.fonts->FindFamilyName(kPixelFamily, &index, &found)) || !found) return false;
  if (FAILED(static_cast<IDWriteFontCollection*>(s.fonts.Get())->GetFontFamily(index, &family))) return false;
  if (FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STRETCH_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, &font)))
    return false;
  return SUCCEEDED(font->CreateFontFace(&s.pixel_face));
}

Shared& shared() {
  // Intentionally never destroyed: releasing COM objects after the entry point's CoUninitialize would crash.
  static Shared& s = *new Shared([] {
    Shared v;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, v.d2d.GetAddressOf()))) return v;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                   reinterpret_cast<IUnknown**>(v.dwrite.GetAddressOf()))))
      return v;
    if (!build_fonts(v)) return v;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&v.wic))))
      return v;
    v.ok = true;
    return v;
  }());
  return s;
}

D2D1_COLOR_F color_of(Rgb c) { return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f); }
D2D1_RECT_F rect_f(RectI r) { return D2D1::RectF(float(r.l), float(r.t), float(r.r), float(r.b)); }

}  // namespace

bool load_rcdata(int id, const void*& data, DWORD& size) {
  HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
  if (!res) return false;
  HGLOBAL h = LoadResource(nullptr, res);
  if (!h) return false;
  data = LockResource(h);
  size = SizeofResource(nullptr, res);
  return data && size;
}

bool Gfx::DitherKey::operator<(const DitherKey& o) const {
  auto k = [](const DitherKey& d) {
    return std::make_tuple(d.dark.r, d.dark.g, d.dark.b, d.light.r, d.light.g, d.light.b, d.brightness, d.dot);
  };
  return k(*this) < k(o);
}

Gfx::Gfx() = default;
Gfx::~Gfx() = default;

bool Gfx::init_hwnd(HWND hwnd) {
  Shared& s = shared();
  if (!s.ok) return false;
  hwnd_ = hwnd;
  wic_bitmap_.Reset();
  RECT rc{};
  GetClientRect(hwnd, &rc);
  w_ = UINT(std::max<LONG>(rc.right, 1));
  h_ = UINT(std::max<LONG>(rc.bottom, 1));
  return create_target();
}

bool Gfx::init_wic(UINT w, UINT h) {
  Shared& s = shared();
  if (!s.ok) return false;
  hwnd_ = nullptr;
  w_ = w;
  h_ = h;
  wic_bitmap_.Reset();
  if (FAILED(s.wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &wic_bitmap_)))
    return false;
  return create_target();
}

bool Gfx::create_target() {
  Shared& s = shared();
  rt_.Reset();
  hwnd_rt_.Reset();
  brush_.Reset();
  dither_brushes_.clear();
  cover_brushes_.clear();
  tile_brush_.Reset();
  slots_.clear();
  video_slots_.clear();
  grids_.clear();
  if (hwnd_) {
    // dpi 96: one DIP is one physical pixel, so every coordinate stays on whole pixels.
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f,
        96.0f);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w_, h_));
    if (FAILED(s.d2d->CreateHwndRenderTarget(props, hp, &hwnd_rt_))) return false;
    rt_ = hwnd_rt_;
  } else {
    if (!wic_bitmap_) return false;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(s.d2d->CreateWicBitmapRenderTarget(wic_bitmap_.Get(), props, &rt))) return false;
    rt_ = rt;
  }
  rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
  if (FAILED(rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush_))) return false;
  apply_text_mode();
  return true;
}

void Gfx::set_aliased_text(bool on) {
  aliased_text_ = on;
  apply_text_mode();
}

void Gfx::apply_text_mode() {
  if (!rt_) return;
  Shared& s = shared();
  if (aliased_text_) {
    if (!aliased_params_) {
      // Gamma 1, no contrast boost, no ClearType: coverage is on/off, so text pixels are the exact text colour.
      s.dwrite->CreateCustomRenderingParams(1.0f, 0.0f, 0.0f, DWRITE_PIXEL_GEOMETRY_FLAT,
                                            DWRITE_RENDERING_MODE_ALIASED, &aliased_params_);
    }
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
    if (aliased_params_) rt_->SetTextRenderingParams(aliased_params_.Get());
  } else {
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->SetTextRenderingParams(nullptr);
  }
}

void Gfx::begin() {
  if (!rt_ && (hwnd_ || wic_bitmap_)) create_target();
  if (rt_) rt_->BeginDraw();
}

HRESULT Gfx::end() {
  if (!rt_) return E_FAIL;
  HRESULT hr = rt_->EndDraw();
  if (hr == D2DERR_RECREATE_TARGET) {
    rt_.Reset();
    hwnd_rt_.Reset();
    brush_.Reset();
    dither_brushes_.clear();
    cover_brushes_.clear();
    tile_brush_.Reset();
    slots_.clear();
    video_slots_.clear();
    grids_.clear();
  }
  return hr;
}

void Gfx::resize(UINT w, UINT h) {
  w_ = std::max<UINT>(w, 1);
  h_ = std::max<UINT>(h, 1);
  dither_brushes_.clear();
  if (hwnd_rt_) {
    hwnd_rt_->Resize(D2D1::SizeU(w_, h_));
  } else if (wic_bitmap_) {
    init_wic(w_, h_);
  }
}

void Gfx::set_color(Rgb c) { brush_->SetColor(color_of(c)); }

void Gfx::fill(RectI r, Rgb c) {
  if (!rt_ || r.w() <= 0 || r.h() <= 0) return;
  set_color(c);
  rt_->FillRectangle(rect_f(r), brush_.Get());
}

void Gfx::frame(RectI r, Rgb c, int px) {
  if (px <= 0 || r.w() <= 0 || r.h() <= 0) return;
  px = std::min({px, r.w(), r.h()});
  fill({r.l, r.t, r.r, r.t + px}, c);
  fill({r.l, r.b - px, r.r, r.b}, c);
  fill({r.l, r.t + px, r.l + px, r.b - px}, c);
  fill({r.r - px, r.t + px, r.r, r.b - px}, c);
}

void Gfx::dither_fill(RectI r, Rgb dark, Rgb light, float brightness, int dot) {
  if (!rt_ || r.w() <= 0 || r.h() <= 0) return;
  dot = std::max(dot, 1);
  const DitherKey key{dark, light, brightness, dot};
  auto it = dither_brushes_.find(key);
  if (it == dither_brushes_.end()) {
    // One 4x4-cell tile (the Bayer matrix repeats every 4 cells), tiled from the rect's top-left.
    const int side = 4 * dot;
    std::vector<uint32_t> px(size_t(side) * size_t(side));
    for (int y = 0; y < side; ++y)
      for (int x = 0; x < side; ++x)
        px[size_t(y) * size_t(side) + size_t(x)] = bgra(dither_is_light(x / dot, y / dot, brightness) ? light : dark);
    ComPtr<ID2D1Bitmap> bmp;
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT(side), UINT(side)), px.data(), UINT(side * 4), bp, &bmp))) return;
    ComPtr<ID2D1BitmapBrush> bb;
    D2D1_BITMAP_BRUSH_PROPERTIES props = D2D1::BitmapBrushProperties(
        D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    if (FAILED(rt_->CreateBitmapBrush(bmp.Get(), props, &bb))) return;
    if (dither_brushes_.size() >= 16) dither_brushes_.clear();
    it = dither_brushes_.emplace(key, bb).first;
  }
  ID2D1BitmapBrush* bb = it->second.Get();
  bb->SetTransform(D2D1::Matrix3x2F::Translation(float(r.l), float(r.t)));
  rt_->FillRectangle(rect_f(r), bb);
}

IDWriteTextFormat* Gfx::format_for(const TextStyle& st) {
  const unsigned long long key = (static_cast<unsigned long long>(std::lround(st.size_px * 100.0f)) << 8) |
                                 (st.face == Face::Pixel ? 16u : 0u) | (st.wrap ? 8u : 0u) | (st.bold ? 4u : 0u) | static_cast<unsigned>(st.align);
  auto it = formats_.find(key);
  if (it != formats_.end()) return it->second.Get();
  Shared& s = shared();
  if (!s.ok) return nullptr;
  ComPtr<IDWriteTextFormat> f;
  if (FAILED(s.dwrite->CreateTextFormat(st.face == Face::Pixel ? kPixelFamily : L"IBM Plex Mono", s.fonts.Get(),
                                        st.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_REGULAR,
                                        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, st.size_px, L"en-us",
                                        &f)))
    return nullptr;
  f->SetWordWrapping(st.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
  f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  f->SetTextAlignment(st.align == TextStyle::Center  ? DWRITE_TEXT_ALIGNMENT_CENTER
                      : st.align == TextStyle::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                     : DWRITE_TEXT_ALIGNMENT_LEADING);
  return formats_.emplace(key, f).first->second.Get();
}

// One line of the pixel font, filled from its outlines: they lie on whole pixels at 11 px and its multiples, where
// DirectWrite's own modes drop single corner pixels (aliased) or smear them (grayscale). The baseline sits one em under
// the top of the line and a line is 14/11 em. False when the font lacks a character of `s`: DrawText then falls back
// to another font.
bool Gfx::pixel_line(std::wstring_view s, RectI r, Rgb c, const TextStyle& st) {
  const auto key = std::make_pair(std::wstring(s), st.size_px);
  auto it = pixel_lines_.find(key);
  if (it == pixel_lines_.end()) {
    ComPtr<ID2D1PathGeometry> path;
    std::vector<UINT32> chars(s.begin(), s.end());
    std::vector<UINT16> glyphs(s.size());
    IDWriteFontFace* face = shared().pixel_face.Get();
    if (FAILED(face->GetGlyphIndices(chars.data(), UINT32(chars.size()), glyphs.data()))) return false;
    if (std::find(glyphs.begin(), glyphs.end(), UINT16(0)) == glyphs.end()) {
      ComPtr<ID2D1GeometrySink> sink;
      if (FAILED(shared().d2d->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)) ||
          FAILED(face->GetGlyphRunOutline(st.size_px, glyphs.data(), nullptr, nullptr, UINT32(glyphs.size()), FALSE,
                                          FALSE, sink.Get())) ||
          FAILED(sink->Close()))
        return false;
    }
    if (pixel_lines_.size() >= 512) pixel_lines_.clear();
    it = pixel_lines_.emplace(key, path).first;
  }
  if (!it->second) return false;
  const int w = int(std::ceil(float(s.size()) * st.size_px * 7.0f / 11.0f)), h = int(std::lround(st.size_px * 14.0f / 11.0f));
  int x = r.l;
  if (st.align == TextStyle::Center) x += std::max(0, (r.w() - w) / 2);
  if (st.align == TextStyle::Right) x = std::max(r.l, r.r - w);
  const float y = float(r.t + (r.h() - h) / 2) + std::round(st.size_px);
  const bool whole = std::fmod(st.size_px, 11.0f) == 0.0f, clip = w > r.w();
  if (clip) rt_->PushAxisAlignedClip(rect_f(r), D2D1_ANTIALIAS_MODE_ALIASED);
  D2D1_MATRIX_3X2_F old{};
  rt_->GetTransform(&old);
  rt_->SetTransform(D2D1::Matrix3x2F::Translation(float(x), y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
  if (!whole) rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  set_color(c);
  rt_->FillGeometry(it->second.Get(), brush_.Get());
  rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
  rt_->SetTransform(old);
  if (clip) rt_->PopAxisAlignedClip();
  return true;
}

void Gfx::text(std::wstring_view s, RectI r, Rgb c, TextStyle st) {
  if (!rt_ || s.empty() || r.w() <= 0 || r.h() <= 0) return;
  IDWriteTextFormat* f = format_for(st);
  if (!f) return;
  if (st.face == Face::Pixel && !st.wrap && pixel_line(s, r, c, st)) return;
  set_color(c);
  rt_->DrawText(s.data(), UINT32(s.size()), f, rect_f(r), brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

Size Gfx::measure(std::wstring_view s, TextStyle st) {
  IDWriteTextFormat* f = format_for(st);
  if (!f) return {0, 0};
  ComPtr<IDWriteTextLayout> layout;
  if (FAILED(shared().dwrite->CreateTextLayout(s.data(), UINT32(s.size()), f, 100000.0f, 100000.0f, &layout)))
    return {0, 0};
  DWRITE_TEXT_METRICS m{};
  layout->GetMetrics(&m);
  return {int(std::ceil(m.widthIncludingTrailingWhitespace)), int(std::ceil(m.height))};
}

Size Gfx::measure_wrapped(std::wstring_view s, TextStyle st, int max_w) {
  st.wrap = true;
  IDWriteTextFormat* f = format_for(st);
  if (!f) return {0, 0};
  ComPtr<IDWriteTextLayout> layout;
  if (FAILED(shared().dwrite->CreateTextLayout(s.data(), UINT32(s.size()), f, float(std::max(max_w, 1)), 100000.0f,
                                               &layout)))
    return {0, 0};
  DWRITE_TEXT_METRICS m{};
  layout->GetMetrics(&m);
  return {int(std::ceil(m.width)), int(std::ceil(m.height))};
}

void Gfx::pixel_text(std::string_view s, int x, int y, int scale, Rgb c) {
  if (!rt_ || scale < 1) return;
  for (char ch : s) {
    if (const auto* g = glyph5x7(ch)) {
      for (int row = 0; row < 7; ++row)
        for (int col = 0; col < 5; ++col)
          if ((*g)[size_t(row)][col] == '#')
            fill({x + col * scale, y + row * scale, x + (col + 1) * scale, y + (row + 1) * scale}, c);
    }
    x += 6 * scale;
  }
}

void Gfx::pixel_art(const char* const* rows, int n, int x, int y, int scale, const Palette& p) {
  if (!rt_ || scale < 1) return;
  for (int row = 0; row < n; ++row) {
    for (int col = 0; rows[row][col]; ++col) {
      Rgb c{};
      switch (rows[row][col]) {
        case 'B': c = p.base; break;
        case 'D': c = p.dither; break;
        case 'H': c = p.highlight; break;
        case 'X': c = ((col + row) & 1) ? p.dither : p.base; break;
        default: continue;  // '.' transparent
      }
      fill({x + col * scale, y + row * scale, x + (col + 1) * scale, y + (row + 1) * scale}, c);
    }
  }
}

void Gfx::cell_grid(int slot, RectI dst, int cols, int rows, const std::vector<uint8_t>& cells, Rgb off, Rgb on) {
  if (!rt_ || dst.w() <= 0 || dst.h() <= 0 || cols <= 0 || rows <= 0 || cells.size() != size_t(cols) * size_t(rows)) return;
  CellGrid& gr = grids_[slot];
  if (!gr.bitmap || gr.cols != cols || gr.rows != rows || !(gr.off == off) || !(gr.on == on) || gr.cells != cells) {
    const bool same_size = gr.bitmap && gr.cols == cols && gr.rows == rows;
    // One pixel a cell; DrawBitmap scales it up with nearest-neighbour sampling.
    std::vector<uint32_t>& px = grid_px_;
    px.resize(cells.size());
    const uint32_t c_off = bgra(off), c_on = bgra(on);
    for (size_t i = 0; i < cells.size(); ++i) px[i] = cells[i] ? c_on : c_off;
    if (!same_size || FAILED(gr.bitmap->CopyFromMemory(nullptr, px.data(), UINT(cols * 4)))) {
      gr.bitmap.Reset();
      D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
      if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT(cols), UINT(rows)), px.data(), UINT(cols * 4), bp, &gr.bitmap)))
        return;
    }
    gr.cells = cells;
    gr.cols = cols;
    gr.rows = rows;
    gr.off = off;
    gr.on = on;
  }
  rt_->DrawBitmap(gr.bitmap.Get(), rect_f(dst), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
}

void Gfx::pixels(int slot, int w, int h, const std::vector<uint32_t>& px, float x, float y, float scale) {
  if (!rt_ || w <= 0 || h <= 0 || px.size() != size_t(w) * size_t(h) || scale <= 0) return;
  PixelSlot& ps = slots_[slot];
  if (!ps.bitmap || ps.w != w || ps.h != h || ps.px != px) {
    ps.bitmap.Reset();
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT(w), UINT(h)), px.data(), UINT(w * 4), bp, &ps.bitmap))) return;
    ps.px = px;
    ps.w = w;
    ps.h = h;
  }
  rt_->DrawBitmap(ps.bitmap.Get(), D2D1::RectF(x, y, x + float(w) * scale, y + float(h) * scale), 1.0f,
                  D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
}

void Gfx::video_frame(int slot, int w, int h, const std::vector<uint32_t>& px, RectI src, RectI dst,
                      uint64_t id) {
  if (!rt_ || w <= 0 || h <= 0 || px.size() != size_t(w) * size_t(h) || dst.w() <= 0 || dst.h() <= 0) return;
  src = {std::max(src.l, 0), std::max(src.t, 0), std::min(src.r, w), std::min(src.b, h)};
  if (src.w() <= 0 || src.h() <= 0) return;
  VideoSlot& vs = video_slots_[slot];
  if (!vs.bitmap || vs.w != w || vs.h != h) {
    vs.bitmap.Reset();
    vs.w = vs.h = 0;
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT(w), UINT(h)), px.data(), UINT(w * 4), bp, &vs.bitmap))) return;
    vs.w = w;
    vs.h = h;
  } else if ((id == 0 || id != vs.id) && FAILED(vs.bitmap->CopyFromMemory(nullptr, px.data(), UINT(w * 4)))) {
    return;
  }
  vs.id = id;
  rt_->DrawBitmap(vs.bitmap.Get(), D2D1::RectF(float(dst.l), float(dst.t), float(dst.r), float(dst.b)), 1.0f,
                  D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                  D2D1::RectF(float(src.l), float(src.t), float(src.r), float(src.b)));
}

void Gfx::shade(RectI r, Rgb c, float opacity) {
  if (!rt_ || r.w() <= 0 || r.h() <= 0) return;
  set_color(c);
  brush_->SetOpacity(opacity);
  rt_->FillRectangle(rect_f(r), brush_.Get());
  brush_->SetOpacity(1.0f);
}

void Gfx::dither_cover(RectI r, Rgb c, float coverage, int dot) {
  if (!rt_ || r.w() <= 0 || r.h() <= 0 || coverage <= 0.0f) return;
  if (coverage >= 1.0f) {
    fill(r, c);
    return;
  }
  dot = std::max(dot, 1);
  // 17 distinct patterns exist for a 4x4 Bayer matrix; key on the level so the cache stays small.
  const float level = std::floor(coverage * 16.0f + 0.5f) / 16.0f;
  const DitherKey key{c, Rgb{0, 0, 0}, level, dot};
  auto it = cover_brushes_.find(key);
  if (it == cover_brushes_.end()) {
    const int side = 4 * dot;
    std::vector<uint32_t> px(size_t(side) * size_t(side));
    for (int y = 0; y < side; ++y)
      for (int x = 0; x < side; ++x)
        px[size_t(y) * size_t(side) + size_t(x)] = dither_is_light(x / dot, y / dot, level) ? bgra(c) : 0u;
    ComPtr<ID2D1Bitmap> bmp;
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT(side), UINT(side)), px.data(), UINT(side * 4), bp, &bmp))) return;
    ComPtr<ID2D1BitmapBrush> bb;
    D2D1_BITMAP_BRUSH_PROPERTIES props = D2D1::BitmapBrushProperties(
        D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    if (FAILED(rt_->CreateBitmapBrush(bmp.Get(), props, &bb))) return;
    if (cover_brushes_.size() >= 64) cover_brushes_.clear();
    it = cover_brushes_.emplace(key, bb).first;
  }
  it->second->SetTransform(D2D1::Matrix3x2F::Identity());  // cells counted from the target's origin
  rt_->FillRectangle(rect_f(r), it->second.Get());
}

void Gfx::tile(RectI r, int w, int h, const std::vector<uint32_t>& px) {
  if (!rt_ || r.w() <= 0 || r.h() <= 0 || w <= 0 || h <= 0 || px.size() != size_t(w) * size_t(h)) return;
  if (!tile_brush_ || tile_px_ != px) {
    tile_brush_.Reset();
    ComPtr<ID2D1Bitmap> bmp;
    const D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT(w), UINT(h)), px.data(), UINT(w * 4), bp, &bmp))) return;
    const D2D1_BITMAP_BRUSH_PROPERTIES props = D2D1::BitmapBrushProperties(
        D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    if (FAILED(rt_->CreateBitmapBrush(bmp.Get(), props, &tile_brush_))) return;
    tile_px_ = px;
  }
  rt_->FillRectangle(rect_f(r), tile_brush_.Get());
}

void Gfx::set_transform(float s, float fx, float fy, float tx, float ty) {
  if (!rt_) return;
  rt_->SetTransform(D2D1::Matrix3x2F::Translation(-fx, -fy) * D2D1::Matrix3x2F::Scale(s, s) *
                    D2D1::Matrix3x2F::Translation(tx, ty));
}

void Gfx::reset_transform() {
  if (rt_) rt_->SetTransform(D2D1::Matrix3x2F::Identity());
}

ID2D1Factory* Gfx::d2d() { return shared().ok ? shared().d2d.Get() : nullptr; }
IDWriteFactory5* Gfx::dwrite() { return shared().ok ? shared().dwrite.Get() : nullptr; }
IWICImagingFactory* Gfx::wic() { return shared().ok ? shared().wic.Get() : nullptr; }

bool Gfx::read_pixels(std::vector<uint32_t>& out) const {
  if (!wic_bitmap_) return false;
  WICRect r{0, 0, INT(w_), INT(h_)};
  out.assign(size_t(w_) * size_t(h_), 0);
  return SUCCEEDED(wic_bitmap_->CopyPixels(&r, w_ * 4, UINT(out.size() * 4), reinterpret_cast<BYTE*>(out.data())));
}

bool Gfx::save_png(const std::wstring& path) {
  Shared& s = shared();
  if (!s.ok || !wic_bitmap_) return false;
  ComPtr<IWICStream> stream;
  if (FAILED(s.wic->CreateStream(&stream))) return false;
  if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;
  ComPtr<IWICBitmapEncoder> enc;
  if (FAILED(s.wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc))) return false;
  if (FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;
  ComPtr<IWICBitmapFrameEncode> frame;
  if (FAILED(enc->CreateNewFrame(&frame, nullptr))) return false;
  if (FAILED(frame->Initialize(nullptr))) return false;
  if (FAILED(frame->SetSize(w_, h_))) return false;
  WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;  // every pixel is opaque, so drop alpha
  if (FAILED(frame->SetPixelFormat(&fmt))) return false;
  ComPtr<IWICFormatConverter> conv;
  if (FAILED(s.wic->CreateFormatConverter(&conv))) return false;
  if (FAILED(conv->Initialize(wic_bitmap_.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0.0,
                              WICBitmapPaletteTypeCustom)))
    return false;
  if (FAILED(frame->WriteSource(conv.Get(), nullptr))) return false;
  if (FAILED(frame->Commit())) return false;
  if (FAILED(enc->Commit())) return false;
  return SUCCEEDED(stream->Commit(STGC_DEFAULT));
}

}  // namespace javil
