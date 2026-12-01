#include "shot/shot_window.h"

#include <windows.h>
#include <commdlg.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <optional>

#include "core/format.h"
#include "core/intro_logic.h"
#include "core/ipc.h"
#include "core/settings.h"
#include "core/shot_model.h"
#include "shot/shot_capture.h"
#include "shot/shot_output.h"
#include "shot/shot_render.h"
#include "shot/shot_ui.h"
#include "ui/gfx.h"
#include "ui/widgets.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

constexpr UINT_PTR kAnimTimer = 1;   // ~60 fps while a menu unrolls
constexpr UINT_PTR kCaretTimer = 2;  // 500 ms caret blink while typing
constexpr UINT_PTR kToastTimer = 3;  // hides a "SAVED" style note
constexpr int kMenuUnrollMs = 220;

struct Shot {
  HWND hwnd = nullptr;
  Gfx gfx;
  ScreenGrab grab;
  ComPtr<ID2D1Bitmap> screen;
  ID2D1RenderTarget* screen_owner = nullptr;
  Palette pal{};
  bool animate = true;
  ShotSettings set;
  std::wstring ini;
  std::wstring save_dir;
  ShotUi ui;
  ShotDoc doc;

  enum class Phase { Selecting, Editing } phase = Phase::Selecting;
  RectI sel{};
  bool pressed = false, dragging = false;
  POINT down{}, cursor{};
  RectI hover_win{};

  ShotTool tool = ShotTool::None;
  bool drawing = false, shaping = false, erasing = false, typing = false;
  Stroke live_stroke;
  PointF last;
  Shape live_shape;
  TextItem live_text;
  bool caret_on = true;
  bool slider_drag = false;
  int slider_row = 0;

  std::wstring toast;
  ULONGLONG menu_start = 0;
};

Shot* g_shot = nullptr;

RectI norm(POINT a, POINT b) {
  return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1};
}
bool inside(RectI r, int x, int y) { return x >= r.l && x < r.r && y >= r.t && y < r.b; }
float dpi_scale(const Shot& s, int x, int y) {
  return float(s.grab.monitor_dpi[size_t(monitor_at(s.grab, x, y))]) / 96.0f;
}

void redraw(Shot& s) {
  if (s.hwnd) InvalidateRect(s.hwnd, nullptr, FALSE);
}

// The frozen desktop as a bitmap on the current target (made again if the target changed).
ID2D1Bitmap* screen_bitmap(Shot& s, Gfx& g) {
  if (s.screen && s.screen_owner == g.target()) return s.screen.Get();
  s.screen.Reset();
  s.screen_owner = g.target();
  if (!g.target()) return nullptr;
  const D2D1_BITMAP_PROPERTIES bp =
      D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  g.target()->CreateBitmap(D2D1::SizeU(UINT(s.grab.virt.w()), UINT(s.grab.virt.h())), s.grab.px.data(),
                           UINT(s.grab.virt.w() * 4), bp, &s.screen);
  return s.screen.Get();
}

// Everything but `lit` is dimmed with a dither of the base colour (the whole screen when lit is empty).
void dim_outside(Gfx& g, const Shot& s, RectI lit, int dot) {
  const int w = s.grab.virt.w(), h = s.grab.virt.h();
  const float k = 0.55f;
  if (lit.w() <= 0 || lit.h() <= 0) {
    g.dither_cover({0, 0, w, h}, s.pal.base, k, dot);
    return;
  }
  g.dither_cover({0, 0, w, lit.t}, s.pal.base, k, dot);
  g.dither_cover({0, lit.b, w, h}, s.pal.base, k, dot);
  g.dither_cover({0, lit.t, lit.l, lit.b}, s.pal.base, k, dot);
  g.dither_cover({lit.r, lit.t, w, lit.b}, s.pal.base, k, dot);
}

void plate(Gfx& g, const Palette& pal, const std::wstring& text, int cx, int top, float scale) {
  const TextStyle st{11.0f * scale, true, TextStyle::Center};
  const Size t = g.measure(text, st);
  const int w = t.w + int(18 * scale), h = int(22 * scale);
  const RectI r{cx - w / 2, top, cx - w / 2 + w, top + h};
  g.fill(r, pal.base);
  g.frame(r, pal.highlight, 1);
  g.text(text, r, pal.highlight, st);
}

std::optional<ShotItem> live_item(const Shot& s) {
  if (s.drawing) return ShotItem{s.live_stroke};
  if (s.shaping) return ShotItem{s.live_shape};
  if (s.typing) return ShotItem{s.live_text};
  return std::nullopt;
}

void paint_shot(Gfx& g, Shot& s) {
  ID2D1RenderTarget* rt = g.target();
  if (!rt) return;
  const int w = s.grab.virt.w(), h = s.grab.virt.h();
  if (ID2D1Bitmap* b = screen_bitmap(s, g))
    rt->DrawBitmap(b, D2D1::RectF(0, 0, float(w), float(h)), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);

  if (s.phase == Shot::Phase::Selecting) {
    const float scale = dpi_scale(s, s.cursor.x, s.cursor.y);
    const int dot = std::max(1, int(std::lround(2.0f * scale)));
    const RectI lit = s.dragging ? s.sel : s.hover_win;
    dim_outside(g, s, lit, dot);
    if (lit.w() > 0) g.frame(lit, s.pal.highlight, std::max(2, int(2 * scale)));
    if (s.dragging)
      plate(g, s.pal, std::to_wstring(s.sel.w()) + L" × " + std::to_wstring(s.sel.h()), s.sel.l + int(50 * scale),
            std::max(0, s.sel.t - int(28 * scale)), scale);
    const RectI mon = s.grab.monitors[size_t(monitor_at(s.grab, s.cursor.x, s.cursor.y))];
    plate(g, s.pal, L"DRAG AN AREA   ·   CLICK A WINDOW   ·   SPACE: WHOLE SCREEN   ·   ESC: CANCEL",
          (mon.l + mon.r) / 2, mon.t + int(24 * scale), scale);
    return;
  }

  const float scale = s.ui.scale;
  const int dot = std::max(1, int(std::lround(2.0f * scale)));
  dim_outside(g, s, s.sel, dot);
  rt->PushAxisAlignedClip(D2D1::RectF(float(s.sel.l), float(s.sel.t), float(s.sel.r), float(s.sel.b)),
                          D2D1_ANTIALIAS_MODE_ALIASED);
  const std::optional<ShotItem> live = live_item(s);
  draw_items(rt, s.doc.items(), live ? &*live : nullptr, 0, 0);
  if (s.typing && s.caret_on) {
    // The caret after the last character of the last line.
    TextItem whole = s.live_text;
    measure_text(whole);
    const size_t nl = s.live_text.text.find_last_of(L'\n');
    const int lines = 1 + int(std::count(s.live_text.text.begin(), s.live_text.text.end(), L'\n'));
    TextItem last = s.live_text;
    last.text = nl == std::wstring::npos ? s.live_text.text : s.live_text.text.substr(nl + 1);
    const float x = s.live_text.pos.x + (last.text.empty() ? 0.0f : (measure_text(last), last.w));
    const float line_h = whole.h / float(lines);
    const float y = s.live_text.pos.y + line_h * float(lines - 1);
    g.fill({int(x) + 1, int(y + line_h * 0.12f), int(x) + 1 + std::max(2, int(scale * 2)), int(y + line_h * 0.92f)},
           s.live_text.colour);
  }
  if (s.tool == ShotTool::Eraser && inside(s.sel, s.cursor.x, s.cursor.y) && !inside(s.ui.bar, s.cursor.x, s.cursor.y)) {
    // The eraser's reach, as a ring.
    ComPtr<ID2D1SolidColorBrush> a, b;
    rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.8f), &a);
    rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.9f), &b);
    const D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(float(s.cursor.x), float(s.cursor.y)), s.set.eraser.size / 2,
                                         s.set.eraser.size / 2);
    rt->DrawEllipse(e, a.Get(), 3.0f);
    rt->DrawEllipse(e, b.Get(), 1.0f);
  }
  rt->PopAxisAlignedClip();
  g.frame(s.sel, s.pal.highlight, std::max(2, int(2 * scale)));

  paint_toolbar(g, s.ui, s.pal, s.tool, s.doc.can_undo());
  paint_menu(g, s.ui, s.pal, s.set);
  if (!s.toast.empty()) {
    paint_tip(g, s.ui, s.pal, s.toast, s.ui.bar);
  } else if (s.ui.hover_button >= 0 && !s.drawing && !s.shaping && !s.erasing) {
    paint_tip(g, s.ui, s.pal, button_tip(Btn(s.ui.hover_button)), s.ui.buttons[size_t(s.ui.hover_button)]);
  }
}

// The selection with its annotations, at the screen's own pixels.
ShotImage export_image(const Shot& s) {
  ShotImage img;
  const RectI r = s.sel;
  if (r.w() <= 0 || r.h() <= 0) return img;
  Gfx g;
  if (!g.init_wic(UINT(r.w()), UINT(r.h()))) return img;
  std::vector<uint32_t> crop(size_t(r.w()) * size_t(r.h()));
  for (int y = 0; y < r.h(); ++y)
    std::copy_n(s.grab.px.begin() + ptrdiff_t(size_t(r.t + y) * size_t(s.grab.virt.w()) + size_t(r.l)), r.w(),
                crop.begin() + ptrdiff_t(size_t(y) * size_t(r.w())));
  g.begin();
  ComPtr<ID2D1Bitmap> b;
  const D2D1_BITMAP_PROPERTIES bp =
      D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  if (SUCCEEDED(g.target()->CreateBitmap(D2D1::SizeU(UINT(r.w()), UINT(r.h())), crop.data(), UINT(r.w() * 4), bp, &b)))
    g.target()->DrawBitmap(b.Get(), D2D1::RectF(0, 0, float(r.w()), float(r.h())));
  draw_items(g.target(), s.doc.items(), nullptr, float(-r.l), float(-r.t));
  if (FAILED(g.end()) || !g.read_pixels(img.px)) return {};
  img.w = r.w();
  img.h = r.h();
  for (uint32_t& p : img.px) p |= 0xFF000000u;
  return img;
}

void set_toast(Shot& s, const std::wstring& text) {
  s.toast = text;
  if (s.hwnd) SetTimer(s.hwnd, kToastTimer, 2200, nullptr);
  redraw(s);
}

void commit_text(Shot& s) {
  if (!s.typing) return;
  s.typing = false;
  if (s.hwnd) KillTimer(s.hwnd, kCaretTimer);
  if (!s.live_text.text.empty()) {
    measure_text(s.live_text);
    s.doc.add(s.live_text);
  }
  redraw(s);
}

void sync_live_text(Shot& s) {
  if (!s.typing) return;
  s.live_text.font = s.set.text.font;
  s.live_text.size = s.set.text.size;
  s.live_text.colour = s.set.text.colour;
  s.live_text.opacity = s.set.text.opacity;
  s.live_text.bold = s.set.text.bold;
  s.live_text.italic = s.set.text.italic;
}

void open_menu(Shot& s, ShotTool t) {
  layout_menu(s.ui, t);
  s.ui.menu_open = s.animate ? 0.0f : 1.0f;
  s.menu_start = GetTickCount64();
  if (s.hwnd && s.animate) SetTimer(s.hwnd, kAnimTimer, 15, nullptr);
  redraw(s);
}

void pick_tool(Shot& s, ShotTool t) {
  commit_text(s);
  if (s.tool == t) {
    // The same tool again: its menu folds away or comes back; the tool stays.
    if (s.ui.menu_tool == t) layout_menu(s.ui, ShotTool::None);
    else open_menu(s, t);
  } else {
    s.tool = t;
    open_menu(s, t);
  }
  redraw(s);
}

void enter_editing(Shot& s, RectI sel) {
  sel = {std::max(sel.l, 0), std::max(sel.t, 0), std::min(sel.r, s.grab.virt.w()), std::min(sel.b, s.grab.virt.h())};
  if (sel.w() < 2 || sel.h() < 2) return;
  s.sel = sel;
  s.phase = Shot::Phase::Editing;
  const int cx = (sel.l + sel.r) / 2, cy = (sel.t + sel.b) / 2;
  const RectI screen = s.grab.monitors[size_t(monitor_at(s.grab, cx, cy))];
  layout_toolbar(s.ui, sel, screen, dpi_scale(s, cx, cy));
  redraw(s);
}

void close_shot(Shot& s) {
  commit_text(s);
  save_shot_settings(s.ini, s.set);
  if (s.hwnd) DestroyWindow(s.hwnd);
}

void do_action(Shot& s, Btn b) {
  commit_text(s);
  switch (b) {
    case Btn::Undo:
      if (s.doc.undo()) redraw(s);
      return;
    case Btn::Close: close_shot(s); return;
    default: break;
  }
  const ShotImage img = export_image(s);
  if (img.px.empty()) {
    set_toast(s, L"COULDN'T MAKE THE IMAGE");
    return;
  }
  switch (b) {
    case Btn::Save: {
      const std::wstring path = save_as(s.hwnd, img, s.save_dir, shot_file_name());
      if (!path.empty()) set_toast(s, L"SAVED");
      break;
    }
    case Btn::Copy: set_toast(s, copy_image(s.hwnd, img) ? L"COPIED" : L"COULDN'T COPY"); break;
    case Btn::Print:
      if (print_image(s.hwnd, img)) set_toast(s, L"SENT TO THE PRINTER");
      break;
    case Btn::Google:
      set_toast(s, search_google(s.hwnd, img) ? L"OPENING GOOGLE LENS IN YOUR BROWSER" : L"COULDN'T OPEN GOOGLE");
      break;
    case Btn::Share:
      // The share panel opens as its own window: let it come in front of this one.
      SetWindowPos(s.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      if (!share_image(s.hwnd, img)) set_toast(s, L"COULDN'T OPEN SHARING");
      break;
    default: break;
  }
}

void pick_custom_colour(Shot& s) {
  static COLORREF custom[16]{};
  const Rgb cur = colour_value(s.set, s.tool);
  CHOOSECOLORW cc{};
  cc.lStructSize = sizeof cc;
  cc.hwndOwner = s.hwnd;
  cc.rgbResult = RGB(cur.r, cur.g, cur.b);
  cc.lpCustColors = custom;
  cc.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (ChooseColorW(&cc)) {
    set_colour(s.set, s.tool, {GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult)});
    sync_live_text(s);
  }
}

// A click on the toolbar or menu. True if it was one.
bool click_ui(Shot& s, int x, int y) {
  const UiHit h = hit_ui(s.ui, s.set, x, y);
  switch (h.kind) {
    case UiHit::Button: {
      const Btn b = Btn(h.index);
      if (tool_of(b) != ShotTool::None) pick_tool(s, tool_of(b));
      else do_action(s, b);
      return true;
    }
    case UiHit::Chip:
      set_chip(s.set, s.ui.menu_tool, h.row, h.index);
      sync_live_text(s);
      redraw(s);
      return true;
    case UiHit::Slider:
      s.slider_drag = true;
      s.slider_row = h.row;
      set_slider(s.set, s.ui.menu_tool, h.row, h.value);
      sync_live_text(s);
      SetCapture(s.hwnd);
      redraw(s);
      return true;
    case UiHit::Swatch:
      set_colour(s.set, s.ui.menu_tool, swatch(h.index));
      sync_live_text(s);
      redraw(s);
      return true;
    case UiHit::CustomColour: pick_custom_colour(s); redraw(s); return true;
    case UiHit::Font:
      if (s.ui.fonts_open) {
        s.ui.fonts_open = false;
      } else {
        if (s.ui.fonts.empty()) s.ui.fonts = installed_fonts(&s.ui.symbol_fonts);
        open_font_list(s.ui, s.set.text.font);
      }
      redraw(s);
      return true;
    case UiHit::FontRow:
      if (h.index < int(s.ui.fonts.size())) s.set.text.font = s.ui.fonts[size_t(h.index)];
      s.ui.fonts_open = false;
      sync_live_text(s);
      redraw(s);
      return true;
    case UiHit::MenuBody: return true;
    default:
      if (s.ui.fonts_open) {  // a click elsewhere closes the font list and does nothing more
        s.ui.fonts_open = false;
        redraw(s);
        return true;
      }
      return false;
  }
}

PointF pf(int x, int y) { return {float(x), float(y)}; }

void start_tool(Shot& s, int x, int y) {
  const PointF p = pf(x, y);
  switch (s.tool) {
    case ShotTool::Draw:
    case ShotTool::Marker: {
      Stroke st;
      st.pts = {p};
      if (s.tool == ShotTool::Draw) {
        st.brush = s.set.draw.brush;
        st.size = s.set.draw.size;
        st.colour = s.set.draw.colour;
        st.opacity = s.set.draw.opacity;
      } else {
        st.marker = s.set.marker.type == MarkerType::Marker;
        st.highlighter = !st.marker;
        st.size = s.set.marker.size;
        st.colour = s.set.marker.colour;
        st.opacity = s.set.marker.opacity;
      }
      s.live_stroke = st;
      s.last = p;
      s.drawing = true;
      break;
    }
    case ShotTool::Shape: {
      Shape sh;
      sh.kind = s.set.shape.kind;
      sh.line = s.set.shape.line;
      sh.head = s.set.shape.head;
      sh.thickness = s.set.shape.thickness;
      sh.colour = s.set.shape.colour;
      sh.opacity = s.set.shape.opacity;
      sh.filled = s.set.shape.filled;
      sh.a = sh.b = p;
      s.live_shape = sh;
      s.shaping = true;
      break;
    }
    case ShotTool::Eraser:
      s.doc.begin_change();
      erase_at(s.doc.changing(), p, s.set.eraser.size / 2, s.set.eraser.whole);
      s.erasing = true;
      break;
    case ShotTool::Text:
      commit_text(s);
      s.live_text = TextItem{};
      s.live_text.pos = {p.x, p.y - s.set.text.size * 0.6f};  // the click is about the middle of the first line
      s.typing = true;
      sync_live_text(s);
      s.caret_on = true;
      if (s.hwnd) SetTimer(s.hwnd, kCaretTimer, 500, nullptr);
      break;
    default: return;
  }
  if (s.hwnd && s.tool != ShotTool::Text) SetCapture(s.hwnd);
  redraw(s);
}

void move_tool(Shot& s, int x, int y, bool shift) {
  const PointF p = pf(x, y);
  if (s.drawing) {
    const float smooth = s.tool == ShotTool::Draw ? s.set.draw.smooth : 0.3f;
    const PointF sm = smooth_point(s.last, p, smooth);
    if (far_enough(s.live_stroke.pts.back(), sm, std::max(1.5f, s.live_stroke.size * 0.12f))) s.live_stroke.pts.push_back(sm);
    s.last = sm;
    redraw(s);
  } else if (s.shaping) {
    s.live_shape.b = shift ? constrain_shape(s.live_shape.kind, s.live_shape.a, p) : p;
    redraw(s);
  } else if (s.erasing) {
    erase_at(s.doc.changing(), p, s.set.eraser.size / 2, s.set.eraser.whole);
    redraw(s);
  }
}

void end_tool(Shot& s, int x, int y) {
  if (s.drawing) {
    s.drawing = false;
    const PointF p = pf(x, y);
    if (far_enough(s.live_stroke.pts.back(), p, 1.0f)) s.live_stroke.pts.push_back(p);  // reach the pointer
    s.doc.add(s.live_stroke);
  } else if (s.shaping) {
    s.shaping = false;
    const PointF d{s.live_shape.b.x - s.live_shape.a.x, s.live_shape.b.y - s.live_shape.a.y};
    if (std::abs(d.x) + std::abs(d.y) > 3) s.doc.add(s.live_shape);
  } else if (s.erasing) {
    s.erasing = false;
    s.doc.end_change();
  }
  if (GetCapture() == s.hwnd) ReleaseCapture();
  redraw(s);
}

void select_down(Shot& s, int x, int y) {
  s.pressed = true;
  s.dragging = false;
  s.down = {x, y};
  SetCapture(s.hwnd);
}

void select_up(Shot& s, int x, int y) {
  if (!s.pressed) return;
  s.pressed = false;
  if (GetCapture() == s.hwnd) ReleaseCapture();
  if (s.dragging && s.sel.w() >= 4 && s.sel.h() >= 4) {
    s.dragging = false;
    enter_editing(s, s.sel);
  } else {
    s.dragging = false;
    enter_editing(s, window_or_monitor_at(s.grab, x, y));
  }
}

void on_key(Shot& s, UINT vk) {
  const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
  if (s.phase == Shot::Phase::Selecting) {
    if (vk == VK_ESCAPE) close_shot(s);
    else if (vk == VK_SPACE || vk == VK_RETURN)
      enter_editing(s, s.grab.monitors[size_t(monitor_at(s.grab, s.cursor.x, s.cursor.y))]);
    else if (ctrl && vk == 'A') enter_editing(s, {0, 0, s.grab.virt.w(), s.grab.virt.h()});
    return;
  }
  if (vk == VK_ESCAPE) {
    if (s.typing) commit_text(s);
    else if (s.ui.fonts_open) {
      s.ui.fonts_open = false;
      redraw(s);
    } else close_shot(s);
    return;
  }
  if (!ctrl) return;
  switch (vk) {
    case 'S': do_action(s, Btn::Save); break;
    case 'C': do_action(s, Btn::Copy); break;
    case 'P': do_action(s, Btn::Print); break;
    case 'G': do_action(s, Btn::Google); break;
    case 'Z':
      if (s.typing) {  // undo while typing drops the text being typed
        s.typing = false;
        redraw(s);
      } else if (shift ? s.doc.redo() : s.doc.undo()) {
        redraw(s);
      }
      break;
    case 'Y':
      commit_text(s);
      if (s.doc.redo()) redraw(s);
      break;
    case 'V':
      if (s.typing && OpenClipboard(s.hwnd)) {
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
          if (const wchar_t* t = static_cast<const wchar_t*>(GlobalLock(h))) {
            for (const wchar_t* c = t; *c; ++c)
              if (*c != L'\r') s.live_text.text += *c;
            GlobalUnlock(h);
          }
        }
        CloseClipboard();
        redraw(s);
      }
      break;
  }
}

void on_char(Shot& s, wchar_t c) {
  if (!s.typing) return;
  if (c == L'\b') {
    if (!s.live_text.text.empty()) s.live_text.text.pop_back();
  } else if (c == L'\r') {
    s.live_text.text += L'\n';
  } else if (c >= 32) {
    s.live_text.text += c;
  } else {
    return;
  }
  s.caret_on = true;
  redraw(s);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Shot* sp = g_shot;
  if (!sp || !sp->hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
  Shot& s = *sp;
  switch (msg) {
    case WM_SETCURSOR: {
      if (LOWORD(lp) != HTCLIENT) break;
      LPCWSTR c = IDC_ARROW;
      if (s.phase == Shot::Phase::Selecting) {
        c = IDC_CROSS;
      } else if (hit_ui(s.ui, s.set, s.cursor.x, s.cursor.y).kind != UiHit::None) {
        c = IDC_HAND;
      } else if (inside(s.sel, s.cursor.x, s.cursor.y)) {
        if (s.tool == ShotTool::Text) c = IDC_IBEAM;
        else if (s.tool != ShotTool::None) c = IDC_CROSS;
      }
      SetCursor(LoadCursorW(nullptr, c));
      return TRUE;
    }
    case WM_MOUSEMOVE: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      s.cursor = {x, y};
      if (s.phase == Shot::Phase::Selecting) {
        if (s.pressed && (s.dragging || std::abs(x - s.down.x) + std::abs(y - s.down.y) > 4)) {
          s.dragging = true;
          s.sel = norm(s.down, {x, y});
        } else if (!s.pressed) {
          s.hover_win = window_or_monitor_at(s.grab, x, y);
        }
        redraw(s);
        return 0;
      }
      if (s.slider_drag) {
        set_slider(s.set, s.ui.menu_tool, s.slider_row, slider_value_at(s.ui, s.slider_row, x));
        sync_live_text(s);
        redraw(s);
        return 0;
      }
      if (s.drawing || s.shaping || s.erasing) {
        move_tool(s, x, y, (wp & MK_SHIFT) != 0);
        return 0;
      }
      const UiHit h = hit_ui(s.ui, s.set, x, y);
      const int hb = h.kind == UiHit::Button ? h.index : -1;
      const bool changed = hb != s.ui.hover_button || h.kind != s.ui.hover.kind || h.index != s.ui.hover.index ||
                           h.row != s.ui.hover.row;
      s.ui.hover = h;
      s.ui.hover_button = hb;
      if (changed || s.tool == ShotTool::Eraser) redraw(s);
      return 0;
    }
    case WM_LBUTTONDOWN: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      s.cursor = {x, y};
      if (s.phase == Shot::Phase::Selecting) {
        select_down(s, x, y);
        return 0;
      }
      if (click_ui(s, x, y)) return 0;
      if (inside(s.sel, x, y) && s.tool != ShotTool::None) {
        start_tool(s, x, y);
      } else if (s.tool == ShotTool::None && !s.doc.can_undo() && s.doc.items().empty() && !inside(s.sel, x, y)) {
        // Nothing drawn yet: a drag outside starts a new selection.
        s.phase = Shot::Phase::Selecting;
        layout_menu(s.ui, ShotTool::None);
        select_down(s, x, y);
      } else {
        commit_text(s);
      }
      return 0;
    }
    case WM_LBUTTONUP: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      if (s.phase == Shot::Phase::Selecting) {
        select_up(s, x, y);
      } else if (s.slider_drag) {
        s.slider_drag = false;
        if (GetCapture() == hwnd) ReleaseCapture();
      } else {
        end_tool(s, x, y);
      }
      return 0;
    }
    case WM_RBUTTONDOWN:
      if (s.phase == Shot::Phase::Selecting) {
        close_shot(s);
      } else if (s.typing) {
        commit_text(s);
      } else if (s.tool != ShotTool::None) {  // right-click puts the tool down
        s.tool = ShotTool::None;
        layout_menu(s.ui, ShotTool::None);
        redraw(s);
      }
      return 0;
    case WM_MOUSEWHEEL:
      if (s.ui.fonts_open) {
        scroll_font_list(s.ui, -GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 3);
        redraw(s);
      }
      return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      if (msg == WM_SYSKEYDOWN && wp == VK_F4) {
        close_shot(s);
        return 0;
      }
      on_key(s, UINT(wp));
      return 0;
    case WM_CHAR:
      on_char(s, wchar_t(wp));
      return 0;
    case WM_TIMER:
      if (wp == kAnimTimer) {
        s.ui.menu_open = ease_out(float(GetTickCount64() - s.menu_start) / float(kMenuUnrollMs));
        if (s.ui.menu_open >= 1.0f) {
          s.ui.menu_open = 1.0f;
          KillTimer(hwnd, kAnimTimer);
        }
        redraw(s);
      } else if (wp == kCaretTimer) {
        s.caret_on = !s.caret_on;
        redraw(s);
      } else if (wp == kToastTimer) {
        KillTimer(hwnd, kToastTimer);
        s.toast.clear();
        redraw(s);
      }
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd, &ps);
      s.gfx.begin();
      paint_shot(s.gfx, s);
      const HRESULT hr = s.gfx.end();
      EndPaint(hwnd, &ps);
      if (hr == D2DERR_RECREATE_TARGET) redraw(s);
      return 0;
    }
    case WM_CLOSE:
      close_shot(s);
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd, kAnimTimer);
      KillTimer(hwnd, kCaretTimer);
      KillTimer(hwnd, kToastTimer);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void load_state(Shot& s) {
  const Settings settings = load_settings(settings_path());
  s.pal = palette_for(settings.theme);
  s.ini = settings_path();
  s.set = load_shot_settings(s.ini);
  s.save_dir = choose_save_dir(settings.save_dir, default_save_dir(), ensure_dir).dir;
}

}  // namespace

int run_shot() {
  if (HWND existing = FindWindowW(kShotClass, nullptr)) {  // one screenshot at a time
    SetForegroundWindow(existing);
    return 0;
  }
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  int rc = 1;
  {
    Shot s;
    g_shot = &s;
    // The screen is frozen first, before any window of ours exists.
    if (grab_screen(s.grab)) {
      load_state(s);
      s.animate = animations_on();
      GetCursorPos(&s.cursor);
      s.cursor.x -= s.grab.virt.l;
      s.cursor.y -= s.grab.virt.t;
      s.hover_win = window_or_monitor_at(s.grab, s.cursor.x, s.cursor.y);
      HINSTANCE inst = GetModuleHandleW(nullptr);
      WNDCLASSEXW wc{};
      wc.cbSize = sizeof wc;
      wc.lpfnWndProc = wnd_proc;
      wc.hInstance = inst;
      wc.lpszClassName = kShotClass;
      if (RegisterClassExW(&wc)) {
        HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kShotClass, L"javil screenshot", WS_POPUP,
                                    s.grab.virt.l, s.grab.virt.t, s.grab.virt.w(), s.grab.virt.h(), nullptr, nullptr,
                                    inst, nullptr);
        if (hwnd) {
          s.hwnd = hwnd;
          if (s.gfx.init_hwnd(hwnd)) {
            ShowWindow(hwnd, SW_SHOW);
            SetForegroundWindow(hwnd);
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
              TranslateMessage(&msg);
              DispatchMessageW(&msg);
            }
            rc = 0;
          } else {
            DestroyWindow(hwnd);
          }
        }
      }
    }
    g_shot = nullptr;
  }
  CoUninitialize();
  return rc;
}

bool render_shot_png(const std::wstring& path, ThemeId theme, float scale, const std::wstring& tool) {
  Shot s;
  const int w = int(1600 * scale), h = int(1000 * scale);
  s.grab.virt = {0, 0, w, h};
  s.grab.monitors = {{0, 0, w, h}};
  s.grab.monitor_dpi = {UINT(96 * scale)};
  // A made-up desktop: a soft gradient with two windows on it.
  s.grab.px.resize(size_t(w) * size_t(h));
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint32_t r = uint32_t(40 + 60 * x / w), g = uint32_t(70 + 80 * y / h), b = 150;
      s.grab.px[size_t(y) * size_t(w) + size_t(x)] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
  auto window = [&](RectI r, uint32_t body) {
    for (int y = r.t; y < r.b; ++y)
      for (int x = r.l; x < r.r; ++x)
        s.grab.px[size_t(y) * size_t(w) + size_t(x)] = y < r.t + int(30 * scale) ? 0xFF2B2B2Bu : body;
  };
  window({int(220 * scale), int(160 * scale), int(1000 * scale), int(640 * scale)}, 0xFFF3F3F3u);
  window({int(760 * scale), int(330 * scale), int(1420 * scale), int(760 * scale)}, 0xFFE8EEF7u);
  s.pal = palette_for(theme);
  s.cursor = {int(600 * scale), int(400 * scale)};
  s.set = ShotSettings{};
  enter_editing(s, {int(260 * scale), int(200 * scale), int(1240 * scale), int(700 * scale)});

  // Sample annotations: each brush, a highlighter, an arrow, shapes and text.
  auto stroke = [&](BrushType b, float y0, Rgb c, float size) {
    Stroke st;
    st.brush = b;
    st.size = size * scale;
    st.colour = c;
    for (int i = 0; i <= 24; ++i)
      st.pts.push_back({(300 + i * 12) * scale, (y0 + 18 * std::sin(i * 0.5f)) * scale});
    s.doc.add(st);
  };
  stroke(BrushType::Round, 260, swatch(3), 5);
  stroke(BrushType::Calligraphy, 320, swatch(8), 12);
  stroke(BrushType::Pencil, 380, swatch(0), 4);
  stroke(BrushType::Dither, 440, swatch(9), 12);
  Stroke hl;
  hl.highlighter = true;
  hl.size = 20 * scale;
  hl.colour = swatch(5);
  hl.opacity = 0.45f;
  hl.pts = {{300 * scale, 520 * scale}, {640 * scale, 520 * scale}};
  s.doc.add(hl);
  Shape arrow;
  arrow.kind = ShapeKind::Arrow;
  arrow.a = {700 * scale, 600 * scale};
  arrow.b = {900 * scale, 460 * scale};
  arrow.thickness = 5 * scale;
  arrow.colour = swatch(3);
  s.doc.add(arrow);
  Shape rect;
  rect.kind = ShapeKind::RoundedRect;
  rect.line = LineStyle::Dashed;
  rect.a = {700 * scale, 250 * scale};
  rect.b = {950 * scale, 380 * scale};
  rect.thickness = 3 * scale;
  rect.colour = swatch(6);
  s.doc.add(rect);
  Shape star;
  star.kind = ShapeKind::Star;
  star.filled = true;
  star.a = {1000 * scale, 260 * scale};
  star.b = {1140 * scale, 390 * scale};
  star.colour = swatch(4);
  star.opacity = 0.8f;
  s.doc.add(star);
  TextItem t;
  t.pos = {980 * scale, 560 * scale};
  t.text = L"Look here";
  t.font = L"Segoe UI";
  t.size = 32 * scale;
  t.bold = true;
  t.colour = swatch(3);
  measure_text(t);
  s.doc.add(t);

  const std::pair<const wchar_t*, ShotTool> tools[] = {{L"draw", ShotTool::Draw},   {L"marker", ShotTool::Marker},
                                                       {L"text", ShotTool::Text},   {L"shape", ShotTool::Shape},
                                                       {L"eraser", ShotTool::Eraser}};
  for (const auto& [key, t2] : tools)
    if (tool == key) {
      s.tool = t2;
      layout_menu(s.ui, t2);
      s.ui.menu_open = 1.0f;
    }
  if (tool == L"fonts") {  // the Text menu with its font list open
    s.tool = ShotTool::Text;
    layout_menu(s.ui, ShotTool::Text);
    s.ui.menu_open = 1.0f;
    s.ui.fonts = installed_fonts(&s.ui.symbol_fonts);
    open_font_list(s.ui, s.set.text.font);
  }
  s.ui.hover_button = int(Btn::Save);

  Gfx g;
  if (!g.init_wic(UINT(w), UINT(h))) return false;
  g.set_scale(scale);
  g.set_aliased_text(true);
  g.begin();
  paint_shot(g, s);
  if (FAILED(g.end())) return false;
  return g.save_png(path);
}

}  // namespace javil
