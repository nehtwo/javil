#include "shot/shot_render.h"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/dither.h"
#include "ui/gfx.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

D2D1_POINT_2F pt(PointF p, float dx, float dy) { return D2D1::Point2F(p.x + dx, p.y + dy); }
D2D1_COLOR_F col(Rgb c, float a = 1.0f) { return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, a); }

ComPtr<ID2D1PathGeometry> curve_path(ID2D1Factory* f, const std::vector<PointF>& pts, float dx, float dy) {
  ComPtr<ID2D1PathGeometry> geo;
  if (FAILED(f->CreatePathGeometry(&geo))) return nullptr;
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

ComPtr<ID2D1PathGeometry> polygon_path(ID2D1Factory* f, const std::vector<PointF>& pts, float dx, float dy, bool closed) {
  ComPtr<ID2D1PathGeometry> geo;
  if (pts.empty() || FAILED(f->CreatePathGeometry(&geo))) return nullptr;
  ComPtr<ID2D1GeometrySink> sink;
  if (FAILED(geo->Open(&sink))) return nullptr;
  sink->SetFillMode(D2D1_FILL_MODE_WINDING);  // a calligraphy outline crossing itself stays filled
  sink->BeginFigure(pt(pts[0], dx, dy), closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
  for (size_t i = 1; i < pts.size(); ++i) sink->AddLine(pt(pts[i], dx, dy));
  sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
  sink->Close();
  return geo;
}

ComPtr<ID2D1StrokeStyle> stroke_style(ID2D1Factory* f, D2D1_CAP_STYLE cap, D2D1_LINE_JOIN join, LineStyle line) {
  const std::vector<float> dashes = dash_pattern(line);
  D2D1_STROKE_STYLE_PROPERTIES p = D2D1::StrokeStyleProperties(
      cap, cap, line == LineStyle::Dotted || line == LineStyle::DashDot ? D2D1_CAP_STYLE_ROUND : cap, join, 10.0f,
      dashes.empty() ? D2D1_DASH_STYLE_SOLID : D2D1_DASH_STYLE_CUSTOM, 0.0f);
  ComPtr<ID2D1StrokeStyle> s;
  f->CreateStrokeStyle(p, dashes.empty() ? nullptr : dashes.data(), UINT32(dashes.size()), &s);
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
  ComPtr<ID2D1Factory> factory;
  rt->GetFactory(&factory);
  ID2D1Factory* f = factory.Get();
  Layer layer(rt, s.opacity);
  ComPtr<ID2D1SolidColorBrush> brush;
  rt->CreateSolidColorBrush(col(s.colour), &brush);
  if (s.marker || s.highlighter) {
    // Flat-tipped: square ends, mitred corners.
    auto geo = curve_path(f, s.pts, dx, dy);
    auto style = stroke_style(f, D2D1_CAP_STYLE_SQUARE, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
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
      if (auto geo = polygon_path(f, calligraphy_outline(dense, s.size), dx, dy, true)) rt->FillGeometry(geo.Get(), brush.Get());
      break;
    }
    case BrushType::Pencil:
    case BrushType::Dither: {
      const bool pencil = s.brush == BrushType::Pencil;
      auto pattern = pattern_brush(rt, s.colour, pencil ? 0.72f : 0.5f, pencil ? 1 : std::max(2, int(s.size / 5)));
      auto geo = curve_path(f, s.pts, dx, dy);
      auto style = stroke_style(f, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
      if (geo && pattern) {
        pattern->SetTransform(D2D1::Matrix3x2F::Translation(dx, dy));  // the grain stays put on the image
        rt->DrawGeometry(geo.Get(), pattern.Get(), pencil ? std::max(1.0f, s.size * 0.7f) : s.size, style.Get());
      }
      break;
    }
    default: {
      auto geo = curve_path(f, s.pts, dx, dy);
      auto style = stroke_style(f, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
      if (geo) rt->DrawGeometry(geo.Get(), brush.Get(), s.size, style.Get());
    }
  }
}

void draw_shape(ID2D1RenderTarget* rt, const Shape& s, float dx, float dy) {
  ComPtr<ID2D1Factory> factory;
  rt->GetFactory(&factory);
  ID2D1Factory* f = factory.Get();
  Layer layer(rt, s.opacity);
  ComPtr<ID2D1SolidColorBrush> brush;
  rt->CreateSolidColorBrush(col(s.colour), &brush);
  const auto style = stroke_style(f, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, s.line);
  const float t = s.thickness;
  const float l = std::min(s.a.x, s.b.x) + dx, tp = std::min(s.a.y, s.b.y) + dy;
  const float r = std::max(s.a.x, s.b.x) + dx, bt = std::max(s.a.y, s.b.y) + dy;
  auto head = [&](PointF from, PointF tip) {
    const auto pts = arrow_head(from, tip, t, s.head);
    auto plain = stroke_style(f, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
    if (s.head == ArrowHead::Filled) {
      if (auto g = polygon_path(f, pts, dx, dy, true)) rt->FillGeometry(g.Get(), brush.Get());
    } else if (auto g = polygon_path(f, pts, dx, dy, false)) {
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
      if (auto g = polygon_path(f, shape_polygon(s.kind, s.a, s.b), dx, dy, true)) {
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
  else if (const auto* tx = std::get_if<TextItem>(&item)) draw_text(rt, *tx, dx, dy);
  // An EraseMark draws nothing: it masks the items before it (draw_items).
}

// The area an erase mark clears: its path widened to its size with round ends, or one circle for a click.
ComPtr<ID2D1Geometry> mark_area(ID2D1Factory* f, const EraseMark& m, float dx, float dy) {
  if (m.pts.empty() || m.size <= 0) return nullptr;
  const float r = m.size / 2;
  if (m.pts.size() == 1) {
    ComPtr<ID2D1EllipseGeometry> e;
    if (FAILED(f->CreateEllipseGeometry(D2D1::Ellipse(pt(m.pts[0], dx, dy), r, r), &e))) return nullptr;
    return e;
  }
  auto line = polygon_path(f, m.pts, dx, dy, false);
  auto style = stroke_style(f, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, LineStyle::Solid);
  ComPtr<ID2D1PathGeometry> wide;
  if (!line || FAILED(f->CreatePathGeometry(&wide))) return nullptr;
  ComPtr<ID2D1GeometrySink> sink;
  if (FAILED(wide->Open(&sink))) return nullptr;
  sink->SetFillMode(D2D1_FILL_MODE_WINDING);  // the widened outline overlaps itself where the path turns back
  if (FAILED(line->Widen(m.size, style.Get(), nullptr, sink.Get())) || FAILED(sink->Close())) return nullptr;
  return wide;
}

ComPtr<ID2D1Geometry> combine(ID2D1Factory* f, ID2D1Geometry* a, ID2D1Geometry* b, D2D1_COMBINE_MODE mode) {
  ComPtr<ID2D1PathGeometry> out;
  if (FAILED(f->CreatePathGeometry(&out))) return nullptr;
  ComPtr<ID2D1GeometrySink> sink;
  if (FAILED(out->Open(&sink))) return nullptr;
  if (FAILED(a->CombineWithGeometry(b, mode, nullptr, sink.Get())) || FAILED(sink->Close())) return nullptr;
  return out;
}

ComPtr<ID2D1Geometry> everything_but(ID2D1Factory* f, ID2D1Geometry* cleared) {
  ComPtr<ID2D1RectangleGeometry> all;
  constexpr float kFar = 1 << 20;  // past any screenshot or GIF, in any of the draw paths' coordinates
  if (!cleared || FAILED(f->CreateRectangleGeometry(D2D1::RectF(-kFar, -kFar, kFar, kFar), &all)))
    return nullptr;
  return combine(f, all.Get(), cleared, D2D1_COMBINE_MODE_EXCLUDE);
}

// Where ink may still show, per erase mark, for one list of marks. The last mark (the one an eraser drag is extending)
// gets an area of its own; every other mark (the chain) gets "everything minus it and the later marks before the
// last". Keyed on the marks themselves (items are shared and never change, so the same pointer is the same mark).
struct MaskCache {
  ItemList::Ptrs chain;  // the marks but the last, in order
  float dx = 0, dy = 0;
  ComPtr<ID2D1Factory> factory;  // the factory the geometries below were built with (held, so its address stays unique)
  std::vector<ComPtr<ID2D1Geometry>> visible;  // per chain mark
  ItemList::Ptr last;  // null: no mark
  ComPtr<ID2D1Geometry> last_visible;
};

// The masks for the erase marks in `items`. Several lists of marks are kept, the most recently used first: the live
// overlay draws in tiles, each with the marks that reach it, so a repaint finds every tile's masks again rather than
// building them anew for each tile. A list whose marks but the last are known (an eraser drag extends the last one)
// shares the earlier marks' areas and makes only the last mark's. One set per thread: GIF export draws on a worker.
const MaskCache& masks_for(ID2D1Factory* f, const ItemList& items, float dx, float dy) {
  constexpr size_t kKept = 64;  // more than the tiles of a 4K overlay
  thread_local std::vector<std::unique_ptr<MaskCache>> caches;
  ItemList::Ptrs chain;
  for (const ItemList::Ptr& p : items.ptrs())
    if (std::holds_alternative<EraseMark>(*p)) chain.push_back(p);
  ItemList::Ptr last;
  if (!chain.empty()) {
    last = std::move(chain.back());
    chain.pop_back();
  }
  // Geometries belong to the factory that made them: a cache built for another factory is useless here.
  auto find = [&](bool same_last) {
    return std::find_if(caches.begin(), caches.end(), [&](const std::unique_ptr<MaskCache>& c) {
      return c->dx == dx && c->dy == dy && c->factory.Get() == f && c->chain == chain &&
             (!same_last || c->last == last);
    });
  };
  auto it = find(true);
  if (it == caches.end()) {
    auto made = std::make_unique<MaskCache>();
    MaskCache& c = *made;
    if (const auto known = find(false); known != caches.end()) {
      c = **known;  // the earlier marks' areas, shared
    } else {
      c.chain = std::move(chain);
      c.visible.assign(c.chain.size(), nullptr);
      ComPtr<ID2D1Geometry> cleared;  // the union of the chain marks from here to its end
      for (size_t i = c.chain.size(); i-- > 0;) {
        ComPtr<ID2D1Geometry> area = mark_area(f, std::get<EraseMark>(*c.chain[i]), dx, dy);
        if (!area) continue;
        cleared = cleared ? combine(f, cleared.Get(), area.Get(), D2D1_COMBINE_MODE_UNION) : area;
        c.visible[i] = everything_but(f, cleared.Get());
      }
      c.dx = dx;
      c.dy = dy;
      c.factory = f;
    }
    c.last = std::move(last);
    c.last_visible = c.last ? everything_but(f, mark_area(f, std::get<EraseMark>(*c.last), dx, dy).Get()) : nullptr;
    if (caches.size() < kKept) caches.push_back(std::move(made));
    else caches.back() = std::move(made);  // the least recently used goes
    it = caches.end() - 1;
  }
  std::rotate(caches.begin(), it, it + 1);  // the most recently used first
  return *caches.front();
}

// False (and nothing pushed) if the layer could not be made.
bool push_mask(ID2D1RenderTarget* rt, ID2D1Geometry* visible) {
  ComPtr<ID2D1Layer> layer;
  if (FAILED(rt->CreateLayer(&layer))) return false;
  rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), visible, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE), layer.Get());
  return true;
}

}  // namespace

void draw_items(ID2D1RenderTarget* rt, const ItemList& items, const ShotItem* live, float dx, float dy) {
  if (!rt) return;
  ComPtr<ID2D1Factory> factory;
  rt->GetFactory(&factory);
  if (!factory) return;
  const D2D1_ANTIALIAS_MODE was = rt->GetAntialiasMode();
  const D2D1_TEXT_ANTIALIAS_MODE text_was = rt->GetTextAntialiasMode();
  ComPtr<IDWriteRenderingParams> params_was;
  rt->GetTextRenderingParams(&params_was);
  // Smooth shapes and text, with the default text rendering (custom aliased params need aliased text mode).
  rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  rt->SetTextRenderingParams(nullptr);
  rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  // Every item before the last erase mark is drawn inside one layer masked to where that mark leaves ink showing;
  // inside it, items run in groups that share the same earlier marks after them, each group in a layer masked to
  // where those marks leave ink showing.
  const std::vector<int> next_mark = first_mark_after(items);
  int last_mark = -1;
  for (size_t i = 0; i < items.size(); ++i)
    if (std::holds_alternative<EraseMark>(items[i])) last_mark = int(i);
  const MaskCache* masks = last_mark >= 0 ? &masks_for(factory.Get(), items, dx, dy) : nullptr;
  // The chain index of each mark (its place among the marks), for masks->visible.
  std::vector<int> chain_index(items.size(), -1);
  for (size_t i = 0, k = 0; i < items.size(); ++i)
    if (std::holds_alternative<EraseMark>(items[i])) chain_index[i] = int(k++);
  bool outer = masks && masks->last_visible && push_mask(rt, masks->last_visible.Get());
  int inner = -1;  // the mark whose area the open inner layer shows, -1 for none
  for (size_t i = 0; i < items.size(); ++i) {
    if (int(i) == last_mark) {  // past the last mark: nothing after this is erased
      if (inner >= 0) rt->PopLayer();
      inner = -1;
      if (outer) rt->PopLayer();
      outer = false;
    }
    if (std::holds_alternative<EraseMark>(items[i])) continue;
    int want = next_mark[i] >= 0 && next_mark[i] != last_mark ? next_mark[i] : -1;
    if (want >= 0 && !masks->visible[size_t(chain_index[size_t(want)])]) want = -1;
    if (want != inner) {
      if (inner >= 0) rt->PopLayer();
      inner = -1;
      if (want >= 0 && push_mask(rt, masks->visible[size_t(chain_index[size_t(want)])].Get())) inner = want;
    }
    draw_item(rt, items[i], dx, dy);
  }
  if (inner >= 0) rt->PopLayer();
  if (outer) rt->PopLayer();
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
