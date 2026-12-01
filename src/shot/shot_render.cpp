#include "shot/shot_render.h"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>

#include "core/dither.h"
#include "ui/gfx.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

D2D1_POINT_2F pt(PointF p, float dx, float dy) { return D2D1::Point2F(p.x + dx, p.y + dy); }
D2D1_COLOR_F col(Rgb c, float a = 1.0f) { return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, a); }

ComPtr<ID2D1PathGeometry> curve_path(const std::vector<PointF>& pts, float dx, float dy) {
  ComPtr<ID2D1PathGeometry> geo;
  if (FAILED(Gfx::d2d()->CreatePathGeometry(&geo))) return nullptr;
  ComPtr<ID2D1GeometrySink> sink;
  if (FAILED(geo->Open(&sink))) return nullptr;
  sink->BeginFigure(pt(pts[0], dx, dy), D2D1_FIGURE_BEGIN_HOLLOW);
  if (pts.size() == 1) {
    sink->AddLine(pt({pts[0].x + 0.01f, pts[0].y}, dx, dy));  // a dot
  } else {
    for (const Bezier& b : smooth_curve(pts))
      sink->AddBezier(D2D1::BezierSegment(pt(b.c1, dx, dy), pt(b.c2, dx, dy), pt(b.p1, dx, dy)));
  }
  sink->EndFigure(D2D1_FIGURE_END_OPEN);
  sink->Close();
  return geo;
}

ComPtr<ID2D1PathGeometry> polygon_path(const std::vector<PointF>& pts, float dx, float dy, bool closed) {
  ComPtr<ID2D1PathGeometry> geo;
  if (pts.empty() || FAILED(Gfx::d2d()->CreatePathGeometry(&geo))) return nullptr;
  ComPtr<ID2D1GeometrySink> sink;
  if (FAILED(geo->Open(&sink))) return nullptr;
  sink->SetFillMode(D2D1_FILL_MODE_WINDING);  // a calligraphy outline crossing itself stays filled
  sink->BeginFigure(pt(pts[0], dx, dy), closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
  for (size_t i = 1; i < pts.size(); ++i) sink->AddLine(pt(pts[i], dx, dy));
  sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
  sink->Close();
  return geo;
}

ComPtr<ID2D1StrokeStyle> stroke_style(D2D1_CAP_STYLE cap, D2D1_LINE_JOIN join, LineStyle line) {
  const std::vector<float> dashes = dash_pattern(line);
  D2D1_STROKE_STYLE_PROPERTIES p = D2D1::StrokeStyleProperties(
      cap, cap, line == LineStyle::Dotted || line == LineStyle::DashDot ? D2D1_CAP_STYLE_ROUND : cap, join, 10.0f,
      dashes.empty() ? D2D1_DASH_STYLE_SOLID : D2D1_DASH_STYLE_CUSTOM, 0.0f);
  ComPtr<ID2D1StrokeStyle> s;
  Gfx::d2d()->CreateStrokeStyle(p, dashes.empty() ? nullptr : dashes.data(), UINT32(dashes.size()), &s);
  return s;
}

// A brush painting `c` on a fine Bayer pattern: grain for the pencil, javil's own dither for the dither brush.
ComPtr<ID2D1BitmapBrush> pattern_brush(ID2D1RenderTarget* rt, Rgb c, float coverage, int cell) {
  const int side = 4 * cell;
  std::vector<uint32_t> px(size_t(side) * size_t(side), 0);
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x)
      if (dither_is_light(x / cell, y / cell, coverage))
        px[size_t(y) * size_t(side) + size_t(x)] = 0xFF000000u | (uint32_t(c.r) << 16) | (uint32_t(c.g) << 8) | c.b;
  ComPtr<ID2D1Bitmap> bmp;
  const D2D1_BITMAP_PROPERTIES bp =
      D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  if (FAILED(rt->CreateBitmap(D2D1::SizeU(UINT(side), UINT(side)), px.data(), UINT(side * 4), bp, &bmp)))
    return nullptr;
  ComPtr<ID2D1BitmapBrush> bb;
  rt->CreateBitmapBrush(bmp.Get(),
                        D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP,
                                                    D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR),
                        &bb);
  return bb;
}

// Everything inside runs at `opacity` as one layer, so a stroke crossing itself doesn't darken where it overlaps.
struct Layer {
  ID2D1RenderTarget* rt;
  bool pushed = false;
  Layer(ID2D1RenderTarget* r, float opacity) : rt(r) {
    if (opacity >= 0.999f) return;
    ComPtr<ID2D1Layer> layer;
    if (FAILED(rt->CreateLayer(&layer))) return;
    rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                        D2D1::IdentityMatrix(), std::clamp(opacity, 0.0f, 1.0f)),
                  layer.Get());
    pushed = true;
  }
  ~Layer() {
    if (pushed) rt->PopLayer();
  }
};

void draw_stroke(ID2D1RenderTarget* rt, const Stroke& s, float dx, float dy) {
  if (s.pts.empty()) return;
  Layer layer(rt, s.opacity);
  ComPtr<ID2D1SolidColorBrush> brush;
  rt->CreateSolidColorBrush(col(s.colour), &brush);
  if (s.marker || s.highlighter) {
    // Flat-tipped: square ends, mitred corners.
    auto geo = curve_path(s.pts, dx, dy);
    auto style = stroke_style(D2D1_CAP_STYLE_SQUARE, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
    if (geo) rt->DrawGeometry(geo.Get(), brush.Get(), s.size, style.Get());
    return;
  }
  switch (s.brush) {
    case BrushType::Calligraphy: {
      // Smooth the centre line first, then build the nib's outline along it.
      std::vector<PointF> dense;
      for (const Bezier& b : smooth_curve(s.pts))
        for (int i = 0; i < 6; ++i) {
          const float t = float(i) / 6.0f, u = 1 - t;
          dense.push_back({u * u * u * b.p0.x + 3 * u * u * t * b.c1.x + 3 * u * t * t * b.c2.x + t * t * t * b.p1.x,
                           u * u * u * b.p0.y + 3 * u * u * t * b.c1.y + 3 * u * t * t * b.c2.y + t * t * t * b.p1.y});
        }
      dense.push_back(s.pts.back());
      if (auto geo = polygon_path(calligraphy_outline(dense, s.size), dx, dy, true)) rt->FillGeometry(geo.Get(), brush.Get());
      break;
    }
    case BrushType::Pencil:
    case BrushType::Dither: {
      const bool pencil = s.brush == BrushType::Pencil;
      auto pattern = pattern_brush(rt, s.colour, pencil ? 0.72f : 0.5f, pencil ? 1 : std::max(2, int(s.size / 5)));
      auto geo = curve_path(s.pts, dx, dy);
      auto style = stroke_style(D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
      if (geo && pattern) {
        pattern->SetTransform(D2D1::Matrix3x2F::Translation(dx, dy));  // the grain stays put on the image
        rt->DrawGeometry(geo.Get(), pattern.Get(), pencil ? std::max(1.0f, s.size * 0.7f) : s.size, style.Get());
      }
      break;
    }
    default: {
      auto geo = curve_path(s.pts, dx, dy);
      auto style = stroke_style(D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
      if (geo) rt->DrawGeometry(geo.Get(), brush.Get(), s.size, style.Get());
    }
  }
}

void draw_shape(ID2D1RenderTarget* rt, const Shape& s, float dx, float dy) {
  Layer layer(rt, s.opacity);
  ComPtr<ID2D1SolidColorBrush> brush;
  rt->CreateSolidColorBrush(col(s.colour), &brush);
  const auto style = stroke_style(D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, s.line);
  const float t = s.thickness;
  const float l = std::min(s.a.x, s.b.x) + dx, tp = std::min(s.a.y, s.b.y) + dy;
  const float r = std::max(s.a.x, s.b.x) + dx, bt = std::max(s.a.y, s.b.y) + dy;
  auto head = [&](PointF from, PointF tip) {
    const auto pts = arrow_head(from, tip, t, s.head);
    auto plain = stroke_style(D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
    if (s.head == ArrowHead::Filled) {
      if (auto g = polygon_path(pts, dx, dy, true)) rt->FillGeometry(g.Get(), brush.Get());
    } else if (auto g = polygon_path(pts, dx, dy, false)) {
      rt->DrawGeometry(g.Get(), brush.Get(), s.head == ArrowHead::Thin ? std::max(1.0f, t * 0.6f) : t, plain.Get());
    }
  };
  switch (s.kind) {
    case ShapeKind::Line: rt->DrawLine(pt(s.a, dx, dy), pt(s.b, dx, dy), brush.Get(), t, style.Get()); break;
    case ShapeKind::Arrow: {
      rt->DrawLine(pt(s.a, dx, dy), pt(shaft_end(s.a, s.b, t, s.head), dx, dy), brush.Get(), t, style.Get());
      head(s.a, s.b);
      break;
    }
    case ShapeKind::DoubleArrow: {
      rt->DrawLine(pt(shaft_end(s.b, s.a, t, s.head), dx, dy), pt(shaft_end(s.a, s.b, t, s.head), dx, dy),
                   brush.Get(), t, style.Get());
      head(s.a, s.b);
      head(s.b, s.a);
      break;
    }
    case ShapeKind::Rectangle: {
      const D2D1_RECT_F rc = D2D1::RectF(l, tp, r, bt);
      if (s.filled) rt->FillRectangle(rc, brush.Get());
      rt->DrawRectangle(rc, brush.Get(), t, style.Get());
      break;
    }
    case ShapeKind::RoundedRect: {
      const float rad = std::min({(r - l) / 4, (bt - tp) / 4, 24.0f});
      const D2D1_ROUNDED_RECT rc = D2D1::RoundedRect(D2D1::RectF(l, tp, r, bt), rad, rad);
      if (s.filled) rt->FillRoundedRectangle(rc, brush.Get());
      rt->DrawRoundedRectangle(rc, brush.Get(), t, style.Get());
      break;
    }
    case ShapeKind::Ellipse: {
      const D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F((l + r) / 2, (tp + bt) / 2), (r - l) / 2, (bt - tp) / 2);
      if (s.filled) rt->FillEllipse(e, brush.Get());
      rt->DrawEllipse(e, brush.Get(), t, style.Get());
      break;
    }
    default: {
      if (auto g = polygon_path(shape_polygon(s.kind, s.a, s.b), dx, dy, true)) {
        if (s.filled) rt->FillGeometry(g.Get(), brush.Get());
        rt->DrawGeometry(g.Get(), brush.Get(), t, style.Get());
      }
    }
  }
}

ComPtr<IDWriteTextLayout> text_layout(const TextItem& t) {
  IDWriteFactory5* dw = Gfx::dwrite();
  if (!dw) return nullptr;
  ComPtr<IDWriteTextFormat> f;
  const DWRITE_FONT_WEIGHT weight = t.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
  const DWRITE_FONT_STYLE style = t.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
  const std::wstring family = t.font.empty() ? L"Segoe UI" : t.font;
  if (FAILED(dw->CreateTextFormat(family.c_str(), nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, t.size, L"en-us",
                                  &f)))
    return nullptr;
  f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  const std::wstring text = t.text.empty() ? std::wstring(L" ") : t.text;
  ComPtr<IDWriteTextLayout> layout;
  if (FAILED(dw->CreateTextLayout(text.c_str(), UINT32(text.size()), f.Get(), 100000.0f, 100000.0f, &layout)))
    return nullptr;
  return layout;
}

void draw_text(ID2D1RenderTarget* rt, const TextItem& t, float dx, float dy) {
  auto layout = text_layout(t);
  if (!layout) return;
  ComPtr<ID2D1SolidColorBrush> brush;
  rt->CreateSolidColorBrush(col(t.colour, std::clamp(t.opacity, 0.0f, 1.0f)), &brush);
  rt->DrawTextLayout(D2D1::Point2F(t.pos.x + dx, t.pos.y + dy), layout.Get(), brush.Get());
}

void draw_item(ID2D1RenderTarget* rt, const ShotItem& item, float dx, float dy) {
  if (const auto* st = std::get_if<Stroke>(&item)) draw_stroke(rt, *st, dx, dy);
  else if (const auto* sh = std::get_if<Shape>(&item)) draw_shape(rt, *sh, dx, dy);
  else draw_text(rt, std::get<TextItem>(item), dx, dy);
}

}  // namespace

void draw_items(ID2D1RenderTarget* rt, const std::vector<ShotItem>& items, const ShotItem* live, float dx, float dy) {
  if (!rt || !Gfx::d2d()) return;
  const D2D1_ANTIALIAS_MODE was = rt->GetAntialiasMode();
  const D2D1_TEXT_ANTIALIAS_MODE text_was = rt->GetTextAntialiasMode();
  ComPtr<IDWriteRenderingParams> params_was;
  rt->GetTextRenderingParams(&params_was);
  // Smooth shapes and text, with the default text rendering (custom aliased params need aliased text mode).
  rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  rt->SetTextRenderingParams(nullptr);
  rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  for (const ShotItem& item : items) draw_item(rt, item, dx, dy);
  if (live) draw_item(rt, *live, dx, dy);
  rt->SetAntialiasMode(was);
  rt->SetTextAntialiasMode(text_was);
  rt->SetTextRenderingParams(params_was.Get());
}

bool measure_text(TextItem& t) {
  auto layout = text_layout(t);
  if (!layout) {
    t.font = L"Segoe UI";
    layout = text_layout(t);
    if (!layout) return false;
  }
  DWRITE_TEXT_METRICS m{};
  layout->GetMetrics(&m);
  t.w = m.widthIncludingTrailingWhitespace;
  t.h = m.height;
  return true;
}

std::vector<std::wstring> installed_fonts(std::vector<std::wstring>* symbol) {
  std::vector<std::wstring> out;
  IDWriteFactory5* dw = Gfx::dwrite();
  if (!dw) return out;
  // The system collection includes fonts installed for this user only (Windows 10 1809 and later).
  ComPtr<IDWriteFontCollection1> fonts;
  if (FAILED(dw->GetSystemFontCollection(FALSE, &fonts, TRUE))) return out;
  for (UINT32 i = 0, n = fonts->GetFontFamilyCount(); i < n; ++i) {
    ComPtr<IDWriteFontFamily1> fam;
    if (FAILED(fonts->GetFontFamily(i, &fam))) continue;
    ComPtr<IDWriteLocalizedStrings> names;
    if (FAILED(fam->GetFamilyNames(&names))) continue;
    UINT32 idx = 0;
    BOOL found = FALSE;
    names->FindLocaleName(L"en-us", &idx, &found);
    if (!found) idx = 0;
    UINT32 len = 0;
    if (FAILED(names->GetStringLength(idx, &len))) continue;
    std::wstring name(len + 1, L'\0');
    if (FAILED(names->GetString(idx, name.data(), len + 1))) continue;
    name.resize(len);
    if (name.empty() || name[0] == L'@') continue;  // '@' names are vertical-text variants
    out.push_back(name);
    ComPtr<IDWriteFont> first;
    if (symbol && SUCCEEDED(fam->GetFont(0, &first)) && first->IsSymbolFont()) symbol->push_back(name);
  }
  std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_LESS_THAN;
  });
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

}  // namespace javil
