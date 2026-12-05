// Live drawing's windows and input.
//
// Overlay: one WS_EX_LAYERED topmost tool window over the recorded area, shown from the first time drawing turns on
// (never for a recording nobody draws on), presented with UpdateLayeredWindowIndirect
// from a 32 bpp premultiplied DIB. Each change redraws only the dirty rectangle (marks_changed between the snapshot on
// show and the new one, plus the caret and eraser ring before and after) with a software Direct2D DC render target
// bound to that part of the DIB, in 512 px tiles: the background, the items whose ink reaches the tile, the live
// item, caret and ring. Entering or leaving drawing flips the background's alpha in place. Not
// drawing, the background is alpha 0 and the window is WS_EX_TRANSPARENT | WS_EX_NOACTIVATE (clicks reach the apps
// underneath, ink included); drawing, the background is alpha 1, so the whole area takes clicks, and the window can
// activate to take the keyboard. Its place in the z-order is pinned (WM_WINDOWPOSCHANGING drops z-order changes but
// our own), so activating it never lifts it over the REC bar or the toolbar. The REC bar is raised over both whenever
// they are put on top, and the toolbar, its menus, the font list and tooltips are laid out off the bar.
//
// Toolbar: one layered topmost tool window the size of the REC bar's monitor that never activates, alpha 0 except the
// toolbar scroll, the open menu, the font list and a tooltip, so clicks elsewhere pass through. Painted by the
// editor's shot_ui code with a Gfx software target the size of the dirty rectangle, copied into the window's DIB.
//
// Every input path ends in sync(): a new Annotator version is sent to the sink as a snapshot and repainted; caret
// blinks and eraser-ring moves repaint without a snapshot.
#include "recorder/live_draw.h"

#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <vector>

#include "core/intro_logic.h"  // ease_out
#include "core/session_logic.h"
#include "core/shot_model.h"
#include "recorder/session_ui.h"  // kRecBarClass
#include "shot/shot_render.h"
#include "shot/shot_ui.h"
#include "ui/gfx.h"
#include "ui/widgets.h"  // animations_on

using Microsoft::WRL::ComPtr;

namespace javil {

namespace {

constexpr wchar_t kOverlayClass[] = L"javil.live.overlay";
constexpr wchar_t kToolbarClass[] = L"javil.live.toolbar";
constexpr UINT_PTR kFollowTimer = 1;  // overlay, Window mode: 33 ms, follows the recorded window
constexpr UINT_PTR kCaretTimer = 2;   // overlay: 500 ms caret blink while typing
constexpr UINT_PTR kAnimTimer = 3;    // toolbar: ~60 fps while a menu unrolls
constexpr UINT kFollowMs = 33;
constexpr int kMenuUnrollMs = 220;

bool inside(RectI r, int x, int y) { return x >= r.l && x < r.r && y >= r.t && y < r.b; }
bool empty(RectI r) { return r.w() <= 0 || r.h() <= 0; }
RectI join(RectI a, RectI b) {
  if (empty(a)) return b;
  if (empty(b)) return a;
  return {std::min(a.l, b.l), std::min(a.t, b.t), std::max(a.r, b.r), std::max(a.b, b.b)};
}
RectI overlap(RectI a, RectI b) {
  const RectI r{std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)};
  return empty(r) ? RectI{0, 0, 0, 0} : r;
}
int S(float scale, int v) { return int(std::lround(float(v) * scale)); }
PointF pf(int x, int y) { return {float(x), float(y)}; }

bool register_class(const wchar_t* name, WNDPROC proc) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpfnWndProc = proc;
  wc.lpszClassName = name;
  return RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

// A top-down 32 bpp DIB selected into its own memory DC: what UpdateLayeredWindowIndirect shows.
struct Dib {
  HDC dc = nullptr;
  HBITMAP bmp = nullptr;
  HGDIOBJ old = nullptr;
  uint32_t* px = nullptr;
  int w = 0, h = 0;

  bool make(int width, int height) {
    free();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dc = CreateCompatibleDC(nullptr);
    bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!bmp || !bits) {
      free();
      return false;
    }
    old = SelectObject(dc, bmp);
    px = static_cast<uint32_t*>(bits);
    w = width;
    h = height;
    return true;
  }
  void free() {
    if (dc && old) SelectObject(dc, old);
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
    dc = nullptr;
    bmp = nullptr;
    old = nullptr;
    px = nullptr;
    w = h = 0;
  }
  ~Dib() { free(); }
};

// Shows `dib` in the layered window `h`; only `dirty` (window px) changed. `at` moves the window as well.
bool present(HWND h, const Dib& dib, RectI dirty, const POINT* at) {
  POINT src{0, 0};
  SIZE size{dib.w, dib.h};
  BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  RECT d{dirty.l, dirty.t, dirty.r, dirty.b};
  UPDATELAYEREDWINDOWINFO info{};
  info.cbSize = sizeof info;
  info.pptDst = at;
  info.psize = &size;
  info.hdcSrc = dib.dc;
  info.pptSrc = &src;
  info.pblend = &bf;
  info.dwFlags = ULW_ALPHA;
  info.prcDirty = at ? nullptr : &d;
  return UpdateLayeredWindowIndirect(h, &info) != FALSE;
}

// The REC bar of this thread's recording, if there is one.
HWND find_rec_bar() {
  HWND found = nullptr;
  EnumThreadWindows(
      GetCurrentThreadId(),
      [](HWND h, LPARAM lp) -> BOOL {
        wchar_t cls[64];
        if (GetClassNameW(h, cls, 64) && std::wcscmp(cls, kRecBarClass) == 0) {
          *reinterpret_cast<HWND*>(lp) = h;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&found));
  return found;
}

// The REC bar back on top of the topmost windows (above the overlay and toolbar), so it always takes clicks.
void raise_rec_bar() {
  if (const HWND bar = find_rec_bar())
    SetWindowPos(bar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

RectI monitor_rect(HMONITOR m, float* scale) {
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  if (!GetMonitorInfoW(m, &mi)) return {0, 0, 0, 0};
  if (scale) {
    UINT dx = 96, dy = 96;
    *scale = SUCCEEDED(GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy)) ? float(dx) / 96.0f : 1.0f;
  }
  return {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
}

// The custom colour dialog is a window too: excluded from capture like the rest, or closed at once. Its handle goes
// to the HWND that lCustData points at, so finish() can cancel it.
UINT_PTR CALLBACK colour_hook(HWND dlg, UINT msg, WPARAM, LPARAM lp) {
  if (msg == WM_INITDIALOG) {
    const auto* cc = reinterpret_cast<const CHOOSECOLORW*>(lp);
    if (cc && cc->lCustData) *reinterpret_cast<HWND*>(cc->lCustData) = dlg;
    if (!SetWindowDisplayAffinity(dlg, WDA_EXCLUDEFROMCAPTURE)) PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
  }
  return 0;
}

// The top visible window under `p` that can take the keyboard and is not this process's, else the shell's desktop
// window: where the keyboard goes when drawing ends and the window that had it before is gone.
HWND next_foreground(POINT p) {
  struct Find {
    POINT p;
    DWORD self;
    HWND found;
  } f{p, GetCurrentProcessId(), nullptr};
  EnumWindows(  // top-level windows, topmost first
      [](HWND h, LPARAM lp) -> BOOL {
        auto& f = *reinterpret_cast<Find*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == f.self || !IsWindowVisible(h) || IsIconic(h) || !IsWindowEnabled(h)) return TRUE;
        if (GetWindowLongPtrW(h, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) return TRUE;
        BOOL cloaked = FALSE;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
        RECT r{};
        if (!GetWindowRect(h, &r) || !PtInRect(&r, f.p)) return TRUE;
        f.found = h;
        return FALSE;
      },
      reinterpret_cast<LPARAM>(&f));
  return f.found ? f.found : GetShellWindow();
}

}  // namespace

struct LiveDraw::Impl {
  // Set at create.
  CaptureTarget target{};
  Palette pal{};
  std::wstring ini;
  Sink sink;
  std::function<void()> on_left;
  ShotSettings set;
  Annotator ann{set, [](TextItem& t) { measure_text(t); }};
  bool loaded = false;  // [shot] read: at the first set_drawing(true)
  bool animate = true;

  // Overlay.
  HWND overlay = nullptr;
  Dib dib;
  ComPtr<ID2D1DCRenderTarget> rt;
  RectI area{};  // screen px; its top-left is drawing_origin
  bool shown = false, visible = false, drawing = false;
  bool own_z = false;  // our own z-order change is under way (WM_WINDOWPOSCHANGING lets it through)
  bool full = true;    // the whole overlay must be redrawn
  std::shared_ptr<const MarksSnapshot> marks = std::make_shared<const MarksSnapshot>();  // the newest (sent)
  std::shared_ptr<const MarksSnapshot> painted = marks;                               // on show
  RectI painted_extras{};  // the caret and ring as last drawn, overlay px
  uint64_t sent = 0;
  POINT cursor{};  // content px, from the last mouse message
  bool pointer_in = false, tracking = false;
  bool caret_on = true;
  HWND before = nullptr;  // had the keyboard before drawing started
  ItemList::Ptrs clipped;  // the items reaching the tile being drawn

  // Toolbar.
  HWND toolbar = nullptr;
  Dib tdib;
  std::unique_ptr<Gfx> tgfx;  // the toolbar's painter, sized to the part being redrawn
  int tg_w = 0, tg_h = 0;
  ShotUi ui;
  RectI mon{};  // the toolbar window's monitor, screen px
  RectI tpainted{};  // window px
  bool tracking_tb = false;
  bool slider_drag = false;
  int slider_row = 0;
  ULONGLONG menu_start = 0;
  bool in_dialog = false;
  HWND dialog = nullptr;  // the colour dialog, while it is open
  int depth = 0;          // window procedures of ours on the stack (in_use)
  ShotTool tb_tool = ShotTool::None;
  bool tb_undo = false, tb_clear = false;

  // ---- overlay ------------------------------------------------------------------------------------------------

  // Where the overlay belongs now (screen px); empty when it should be hidden.
  RectI wanted() const {
    if (target.mode != CaptureMode::Window) return target.rect;
    const HWND w = reinterpret_cast<HWND>(target.hwnd);
    RECT r{};
    if (!IsWindow(w) || IsIconic(w) || FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))
      return {0, 0, 0, 0};
    const PointI o = drawing_origin(target, {r.left, r.top, r.right, r.bottom});
    return {o.x, o.y, o.x + (r.right - r.left), o.y + (r.bottom - r.top)};
  }

  void set_ex_style() {
    LONG_PTR ex = GetWindowLongPtrW(overlay, GWL_EXSTYLE);
    if (drawing) ex &= ~LONG_PTR(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    else ex |= WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
    SetWindowLongPtrW(overlay, GWL_EXSTYLE, ex);
  }

  // Its place in the z-order, given once by show_overlay() (visible or not): on top of the topmost windows, then the
  // REC bar over it. Showing and hiding keep that place, under the bar and the toolbar.
  void place_z() {
    if (!overlay) return;
    own_z = true;
    SetWindowPos(overlay, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    own_z = false;
    raise_rec_bar();
  }
  void set_visible(bool on) {
    if (!overlay || on == visible) return;
    visible = on;
    SetWindowPos(overlay, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | (on ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
  }

  // Window mode: follows the recorded window, hides while it is minimised or gone. A DIB that could not be made
  // for a new size leaves `area` as it was (and no DIB), so the next tick tries again.
  void follow() {
    const RectI r = wanted();
    if (empty(r)) {
      set_visible(false);
      return;
    }
    if (!dib.px || r.w() != dib.w || r.h() != dib.h) {
      if (!dib.make(r.w(), r.h())) {
        set_visible(false);
        return;
      }
      area = r;
      full = true;
      repaint(true);
    } else if (r != area) {
      area = r;
      SetWindowPos(overlay, nullptr, r.l, r.t, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    set_visible(shown);
  }

  // The overlay appears, the first time drawing turns on, and stays from then on (click-through while not drawing).
  void show_overlay() {
    if (!overlay || shown) return;
    shown = true;
    place_z();  // now, even if it shows later (Window mode: the window minimised), so it never lands over the bar
    if (target.mode == CaptureMode::Window) {
      SetTimer(overlay, kFollowTimer, kFollowMs, nullptr);
      follow();  // where the window is now
    } else {
      set_visible(true);
    }
  }

  float scale() const { return ui.scale > 0 ? ui.scale : 1.0f; }

  // The caret after the last character of the text being typed (overlay px), as the editor draws it.
  std::optional<RectI> caret() const {
    if (!drawing || !caret_on || !ann.typing() || !marks->live) return std::nullopt;
    const auto* typed = std::get_if<TextItem>(&*marks->live);
    if (!typed) return std::nullopt;
    TextItem whole = *typed;
    measure_text(whole);
    const size_t nl = typed->text.find_last_of(L'\n');
    const int lines = 1 + int(std::count(typed->text.begin(), typed->text.end(), L'\n'));
    TextItem last = *typed;
    last.text = nl == std::wstring::npos ? typed->text : typed->text.substr(nl + 1);
    const float x = typed->pos.x + (last.text.empty() ? 0.0f : (measure_text(last), last.w));
    const float line_h = whole.h / float(lines);
    const float y = typed->pos.y + line_h * float(lines - 1);
    return RectI{int(x) + 1, int(y + line_h * 0.12f), int(x) + 1 + std::max(2, int(scale() * 2)),
                 int(y + line_h * 0.92f)};
  }

  // The eraser's reach around the pointer, while drawing with the eraser over the overlay.
  bool ring_on() const { return drawing && pointer_in && ann.tool() == ShotTool::Eraser; }
  RectI ring_rect() const {
    if (!ring_on()) return {0, 0, 0, 0};
    const int r = int(std::ceil(set.eraser.size / 2)) + 3;
    return {cursor.x - r, cursor.y - r, cursor.x + r + 1, cursor.y + r + 1};
  }

  // Redraws what changed since the last paint (everything when `full` is set) and shows it.
  void repaint(bool move = false) {
    if (!overlay || !rt || !dib.px) return;
    const std::optional<RectI> car = caret();
    const RectI extras = join(car ? *car : RectI{0, 0, 0, 0}, ring_rect());
    const RectI changed = painted == marks ? RectI{0, 0, 0, 0} : marks_changed(*painted, *marks);
    RectI dirty = full ? RectI{0, 0, dib.w, dib.h} : join(join(changed, painted_extras), extras);
    painted = marks;
    painted_extras = extras;
    full = false;
    dirty = overlap(dirty, {0, 0, dib.w, dib.h});
    if (empty(dirty) && !move) return;
    if (!empty(dirty)) render(dirty, car);
    const POINT at{area.l, area.t};
    present(overlay, dib, dirty, move ? &at : nullptr);
  }

  // Entering or leaving drawing changes only the background (alpha 1 or 0): flipped in place rather than drawn again,
  // which at 4K with many layered items would take a tenth of a second. Ink drawn over the alpha 1 background keeps
  // its pixels (at most one step of alpha apart from ink over nothing).
  void flip_background() {
    if (!overlay || !dib.px) return;
    const uint32_t from = drawing ? 0u : 0x01000000u, to = drawing ? 0x01000000u : 0u;
    GdiFlush();
    for (uint32_t *p = dib.px, *e = dib.px + size_t(dib.w) * size_t(dib.h); p != e; ++p)
      if (*p == from) *p = to;
    present(overlay, dib, {0, 0, dib.w, dib.h}, nullptr);
  }

  // In tiles, each drawing only the items that reach it: the editor's layers (opacity, erase masks) cost their
  // whole target area in software, so a large area drawn at once costs every layer the whole area.
  void render(RectI d, const std::optional<RectI>& car) {
    constexpr int kTile = 512;
    for (int y = d.t; y < d.b; y += kTile)
      for (int x = d.l; x < d.r; x += kTile)
        render_tile({x, y, std::min(x + kTile, d.r), std::min(y + kTile, d.b)}, car);
  }

  void render_tile(RectI d, const std::optional<RectI>& car) {
    // Only the items whose ink reaches the tile (erase marks too: one that misses it hides nothing in it). The erase
    // masks for each tile's marks are kept between repaints (draw_items keeps them per list of marks).
    clipped.clear();
    for (const ItemList::Ptr& it : marks->items.ptrs())
      if (!empty(overlap(ink_bounds(*it), d))) clipped.push_back(it);
    const ShotItem* live = marks->live && !empty(overlap(ink_bounds(*marks->live), d)) ? &*marks->live : nullptr;
    const bool caret_here = car && !empty(overlap(*car, d));
    const bool ring_here = ring_on() && !empty(overlap(ring_rect(), d));
    if (clipped.empty() && !live && !caret_here && !ring_here) {  // nothing reaches it: just the background
      const uint32_t bg = drawing ? 0x01000000u : 0u;
      GdiFlush();  // the DIB's pixels are written directly
      for (int y = d.t; y < d.b; ++y) std::fill_n(dib.px + size_t(y) * size_t(dib.w) + size_t(d.l), d.w(), bg);
      return;
    }
    const RECT rc{d.l, d.t, d.r, d.b};
    if (!rt || FAILED(rt->BindDC(dib.dc, &rc))) return;  // no target (it could not be made again): not this tile
    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Translation(float(-d.l), float(-d.t)));
    rt->Clear(D2D1::ColorF(0, 0, 0, drawing ? 1.0f / 255.0f : 0.0f));  // alpha 1 takes the clicks while drawing
    if (!clipped.empty() || live) {
      const ItemList items = clipped.size() == marks->items.size() ? marks->items : ItemList(std::move(clipped));
      clipped.clear();
      draw_items(rt.Get(), items, live, 0, 0);
    }
    if (caret_here) {
      const auto* typed = std::get_if<TextItem>(&*marks->live);
      ComPtr<ID2D1SolidColorBrush> b;
      const Rgb c = typed ? typed->colour : Rgb{};
      rt->CreateSolidColorBrush(D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f), &b);
      if (b) rt->FillRectangle(D2D1::RectF(float(car->l), float(car->t), float(car->r), float(car->b)), b.Get());
    }
    if (ring_here) {  // as the editor's ring
      ComPtr<ID2D1SolidColorBrush> a, b;
      rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.8f), &a);
      rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.9f), &b);
      const D2D1_ELLIPSE e =
          D2D1::Ellipse(D2D1::Point2F(float(cursor.x), float(cursor.y)), set.eraser.size / 2, set.eraser.size / 2);
      if (a && b) {
        rt->DrawEllipse(e, a.Get(), 3.0f);
        rt->DrawEllipse(e, b.Get(), 1.0f);
      }
    }
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    if (rt->EndDraw() == D2DERR_RECREATE_TARGET) {
      make_target();
      full = true;
    }
  }

  bool make_target() {
    rt.Reset();
    ID2D1Factory* f = Gfx::d2d();
    if (!f) return false;
    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    if (FAILED(f->CreateDCRenderTarget(&props, &rt))) return false;
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);  // ClearType needs an opaque background
    return true;
  }

  // The one place every input path ends: a new version goes to the recording and the screen; then the toolbar
  // follows the tool and undo state.
  void sync(bool send_anyway = false) {
    if (ann.version() != sent || send_anyway) {
      MarksSnapshot m = ann.snapshot();
      if (m.live)
        if (auto* t = std::get_if<TextItem>(&*m.live)) measure_text(*t);  // its size, for the dirty rectangle
      marks = std::make_shared<const MarksSnapshot>(std::move(m));
      sent = ann.version();
      if (sink) sink(marks);
    }
    repaint();
    if (drawing && (ann.tool() != tb_tool || ann.doc().can_undo() != tb_undo ||
                    ann.doc().items().empty() == tb_clear))
      paint_toolbar_window();
  }

  void restart_caret() {
    if (!ann.caret_reset()) return;
    caret_on = true;
    if (overlay) SetTimer(overlay, kCaretTimer, 500, nullptr);
  }
  void typing_maybe_ended() {
    if (!ann.typing() && overlay) KillTimer(overlay, kCaretTimer);
  }
  void commit_text() {
    ann.commit_text();
    typing_maybe_ended();
  }

  void start_tool(int x, int y) {
    if (!ann.press(pf(x, y))) return;
    restart_caret();
    if (ann.tool() != ShotTool::Text) SetCapture(overlay);
  }

  void end_drag() {
    if (ann.busy()) ann.release(pf(cursor.x, cursor.y));
    if (GetCapture() == overlay) ReleaseCapture();
  }

  void on_key(UINT vk) {
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (vk == VK_ESCAPE) {
      if (ann.typing()) {
        commit_text();
      } else {
        leave();
        return;
      }
    } else if (ctrl) {
      switch (vk) {
        case 'Z':
          // While typing, undo (with or without Shift) drops the text being typed.
          if (ann.typing()) ann.undo();
          else if (shift) ann.redo();
          else ann.undo();
          typing_maybe_ended();
          break;
        case 'Y':
          ann.redo();  // commits the text first
          typing_maybe_ended();
          break;
        case 'V':
          if (ann.typing() && OpenClipboard(overlay)) {
            if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
              if (const wchar_t* t = static_cast<const wchar_t*>(GlobalLock(h))) {
                ann.paste(t);
                GlobalUnlock(h);
              }
            }
            CloseClipboard();
            restart_caret();
          }
          break;
      }
    }
    sync();
  }

  // Drawing ends by itself (Esc, the overlay closed): the REC bar hears of it.
  void leave() {
    set_drawing(false);
    if (on_left) on_left();
  }

  LRESULT overlay_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

  // ---- toolbar ------------------------------------------------------------------------------------------------

  // Places the toolbar on the REC bar's monitor against the recorded part of it, off the REC bar.
  void place_toolbar_window() {
    const HWND bar = find_rec_bar();
    RECT br{};
    const bool has_bar = bar && GetWindowRect(bar, &br);
    HMONITOR hm = has_bar ? MonitorFromRect(&br, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (!hm) {  // no bar: the monitor under the bottom centre of the area, like the bar's own
      const POINT p{area.l + area.w() / 2, area.b - 1};
      hm = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    }
    float sc = 1.0f;
    const RectI m = monitor_rect(hm, &sc);
    if (empty(m)) return;
    if (m != mon || !tdib.px) {
      mon = m;
      if (!tdib.make(m.w(), m.h())) return;
      std::fill(tdib.px, tdib.px + size_t(tdib.w) * size_t(tdib.h), 0u);
      const POINT at{m.l, m.t};
      present(toolbar, tdib, {0, 0, m.w(), m.h()}, &at);
      tpainted = {};
    }
    ui.live = true;
    // The menu, font list and tooltips keep off the bar too (shot_ui); the bar is also raised above all of them.
    ui.keep_clear = has_bar ? RectI{br.left, br.top, br.right, br.bottom} : RectI{0, 0, 0, 0};
    const ShotTool open = ui.menu_tool;
    layout_toolbar(ui, live_toolbar_area(area, mon), mon, sc);
    if (has_bar) {  // off the bar: above it, else below it, else beside it
      const RectI k = ui.keep_clear, t = ui.bar;
      const int g = S(sc, 8), w = t.w(), h = t.h();
      auto at = [&](int l, int y) { return RectI{l, y, l + w, y + h}; };
      const RectI moved = first_clear(
          {t, at(t.l, k.t - g - h), at(t.l, k.b + g), at(k.l - g - w, t.t), at(k.r + g, t.t)}, {k}, mon);
      const int dx = moved.l - t.l, dy = moved.t - t.t;
      ui.bar = moved;
      for (RectI& b : ui.buttons)
        if (!empty(b)) b.l += dx, b.r += dx, b.t += dy, b.b += dy;
    }
    layout_menu(ui, open);
    ui.menu_open = open != ShotTool::None ? 1.0f : 0.0f;
    ui.hover = {};
    ui.hover_button = -1;
  }

  // Redraws the toolbar window's changed part: the toolbar, menu, font list and tooltip, now and as they were.
  void paint_toolbar_window() {
    if (!toolbar || !tdib.px) return;
    tb_tool = ann.tool();
    tb_undo = ann.doc().can_undo();
    tb_clear = !ann.doc().items().empty();
    RectI now{};  // screen px
    if (drawing) {
      now = ui.bar;
      if (ui.menu_tool != ShotTool::None) now = join(now, ui.menu);
      if (ui.fonts_open) now = join(now, ui.font_list);
      if (ui.hover_button >= 0)  // a tooltip goes under or over the bar, anywhere along the monitor
        now = join(now, {mon.l, std::min(ui.bar.t, ui.menu_tool != ShotTool::None ? ui.menu.t : ui.bar.t) -
                                     S(ui.scale, 40),
                          mon.r, std::max(ui.bar.b, ui.menu_tool != ShotTool::None ? ui.menu.b : ui.bar.b) +
                                     S(ui.scale, 40)});
      now = overlap(now, mon);
      now = {now.l - mon.l, now.t - mon.t, now.r - mon.l, now.b - mon.t};
    }
    const RectI d = overlap(join(now, tpainted), {0, 0, tdib.w, tdib.h});
    tpainted = now;
    if (empty(d)) return;
    if (!tgfx || d.w() != tg_w || d.h() != tg_h) {
      if (!tgfx) tgfx = std::make_unique<Gfx>();
      if (!tgfx->init_wic(UINT(d.w()), UINT(d.h()))) return;
      tg_w = d.w();
      tg_h = d.h();
    }
    tgfx->begin();
    if (!tgfx->target()) return;
    tgfx->target()->Clear(D2D1::ColorF(0, 0, 0, 0));
    if (drawing) {
      tgfx->set_transform(1.0f, float(mon.l + d.l), float(mon.t + d.t), 0, 0);
      paint_toolbar(*tgfx, ui, pal, ann.tool(), ann.doc().can_undo(), !ann.doc().items().empty());
      paint_menu(*tgfx, ui, pal, set);
      if (ui.hover_button >= 0)
        paint_tip(*tgfx, ui, pal, button_tip(Btn(ui.hover_button)), ui.buttons[size_t(ui.hover_button)]);
      tgfx->reset_transform();
    }
    std::vector<uint32_t> px;
    if (FAILED(tgfx->end()) || !tgfx->read_pixels(px) || px.size() != size_t(d.w()) * size_t(d.h())) {
      tg_w = tg_h = 0;  // made again next time
      return;
    }
    GdiFlush();
    for (int y = 0; y < d.h(); ++y)
      std::memcpy(tdib.px + size_t(d.t + y) * size_t(tdib.w) + size_t(d.l), px.data() + size_t(y) * size_t(d.w()),
                  size_t(d.w()) * 4);
    present(toolbar, tdib, d, nullptr);
  }

  void save_tools() { save_shot_settings(ini, set); }

  void open_menu(ShotTool t) {
    layout_menu(ui, t);
    ui.menu_open = animate ? 0.0f : 1.0f;
    menu_start = GetTickCount64();
    if (animate) SetTimer(toolbar, kAnimTimer, 15, nullptr);
  }

  void pick_tool(ShotTool t) {
    commit_text();
    if (ann.tool() == t) {
      // The same tool again: its menu folds away or comes back; the tool stays.
      if (ui.menu_tool == t) layout_menu(ui, ShotTool::None);
      else open_menu(t);
    } else {
      ann.set_tool(t);
      open_menu(t);
    }
  }

  void pick_custom_colour() {
    static COLORREF custom[16]{};
    const Rgb cur = colour_value(set, ann.tool());
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof cc;
    cc.hwndOwner = overlay;  // modal to the overlay: no drawing meanwhile
    cc.rgbResult = RGB(cur.r, cur.g, cur.b);
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT | CC_ENABLEHOOK;
    cc.lpfnHook = colour_hook;
    cc.lCustData = reinterpret_cast<LPARAM>(&dialog);
    in_dialog = true;
    const bool ok = ChooseColorW(&cc) != FALSE;
    in_dialog = false;
    dialog = nullptr;
    if (ok) {
      set_colour(set, ann.tool(), {GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult)});
      ann.sync_text_style();
      save_tools();
    }
    if (drawing && overlay) SetForegroundWindow(overlay);  // the keyboard back from the dialog
  }

  // A press on the toolbar or menu (screen px), as the editor's click_ui.
  void click_ui(int x, int y) {
    const UiHit h = hit_ui(ui, set, x, y);
    switch (h.kind) {
      case UiHit::Button: {
        const Btn b = Btn(h.index);
        if (tool_of(b) != ShotTool::None) {
          pick_tool(tool_of(b));
        } else if (b == Btn::Undo) {
          commit_text();
          ann.undo();
        } else if (b == Btn::Clear) {
          ann.clear();  // commits text first
          typing_maybe_ended();
        }
        break;
      }
      case UiHit::Chip:
        set_chip(set, ui.menu_tool, h.row, h.index);
        ann.sync_text_style();
        save_tools();
        break;
      case UiHit::Slider:
        slider_drag = true;
        slider_row = h.row;
        set_slider(set, ui.menu_tool, h.row, h.value);
        ann.sync_text_style();
        SetCapture(toolbar);
        break;
      case UiHit::Swatch:
        set_colour(set, ui.menu_tool, swatch(h.index));
        ann.sync_text_style();
        save_tools();
        break;
      case UiHit::CustomColour: pick_custom_colour(); break;
      case UiHit::Font:
        if (ui.fonts_open) {
          ui.fonts_open = false;
        } else {
          if (ui.fonts.empty()) ui.fonts = installed_fonts(&ui.symbol_fonts);
          open_font_list(ui, set.text.font);
        }
        break;
      case UiHit::FontRow:
        if (h.index < int(ui.fonts.size())) set.text.font = ui.fonts[size_t(h.index)];
        ui.fonts_open = false;
        ann.sync_text_style();
        save_tools();
        break;
      case UiHit::MenuBody: break;  // the menu's own background: nothing, the font list stays (as the editor)
      default:
        ui.fonts_open = false;
        break;
    }
    paint_toolbar_window();
    sync();
  }

  // A right-click, on the overlay or the toolbar (as the editor's): commits typing, else puts the tool down.
  void right_click() {
    if (!drawing || in_dialog) return;
    if (ann.typing()) {
      commit_text();
    } else if (ann.tool() != ShotTool::None) {
      ann.set_tool(ShotTool::None);
      layout_menu(ui, ShotTool::None);
      paint_toolbar_window();
    }
    sync();
  }

  void end_slider() {
    if (!slider_drag) return;
    slider_drag = false;
    if (GetCapture() == toolbar) ReleaseCapture();
    save_tools();
  }

  LRESULT toolbar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

  // ---- both -----------------------------------------------------------------------------------------------------

  void set_drawing(bool on);
  void destroy();
};

LRESULT LiveDraw::Impl::overlay_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_NCHITTEST:
      if (!drawing) return HTTRANSPARENT;
      break;
    case WM_MOUSEACTIVATE:
      return drawing ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_WINDOWPOSCHANGING:  // activation never lifts it over the REC bar or the toolbar
      if (!own_z) reinterpret_cast<WINDOWPOS*>(lp)->flags |= SWP_NOZORDER;
      return 0;
    case WM_DPICHANGED:
      return 0;  // physical px: keep the size and place it was given
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {  // shown by UpdateLayeredWindowIndirect: nothing to paint here
      PAINTSTRUCT ps;
      BeginPaint(h, &ps);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_SETCURSOR: {
      if (!drawing || LOWORD(lp) != HTCLIENT) break;
      LPCWSTR c = IDC_ARROW;
      if (ann.tool() == ShotTool::Text) c = IDC_IBEAM;
      else if (ann.tool() != ShotTool::None) c = IDC_CROSS;
      SetCursor(LoadCursorW(nullptr, c));
      return TRUE;
    }
    case WM_MOUSEMOVE: {
      cursor = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      pointer_in = true;
      if (!tracking) {
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, h, 0};
        tracking = TrackMouseEvent(&tme) != FALSE;
      }
      if (ann.busy()) ann.move(pf(cursor.x, cursor.y), (wp & MK_SHIFT) != 0);
      sync();
      return 0;
    }
    case WM_MOUSELEAVE:
      tracking = false;
      pointer_in = false;
      sync();
      return 0;
    case WM_LBUTTONDOWN: {
      cursor = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (!drawing || in_dialog) return 0;
      if (GetForegroundWindow() != h) SetForegroundWindow(h);  // the keyboard back, after a click on another app
      if (ui.fonts_open) {  // a click elsewhere closes the font list and does nothing more
        ui.fonts_open = false;
        paint_toolbar_window();
        return 0;
      }
      if (ann.tool() != ShotTool::None) start_tool(cursor.x, cursor.y);
      else commit_text();
      sync();
      return 0;
    }
    case WM_LBUTTONUP:
      cursor = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (ann.busy()) ann.release(pf(cursor.x, cursor.y));
      if (GetCapture() == h) ReleaseCapture();
      sync();
      return 0;
    case WM_RBUTTONDOWN:
      right_click();
      return 0;
    case WM_CAPTURECHANGED:
      // The mouse went elsewhere mid-drag without a button-up: the stroke ends where the pointer was last seen.
      if (ann.busy() && reinterpret_cast<HWND>(lp) != h) {
        ann.release(pf(cursor.x, cursor.y));
        sync();
      }
      return 0;
    case WM_MOUSEWHEEL:
      if (ui.fonts_open) {
        scroll_font_list(ui, -GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 3);
        paint_toolbar_window();
      }
      return 0;
    case WM_KEYDOWN:
      if (drawing) on_key(UINT(wp));
      return 0;
    case WM_CHAR:
      if (drawing && ann.type(wchar_t(wp))) {
        restart_caret();
        sync();
      }
      return 0;
    case WM_TIMER:
      if (wp == kFollowTimer) {
        follow();
      } else if (wp == kCaretTimer) {
        caret_on = !caret_on;
        repaint();
      }
      return 0;
    case WM_CLOSE:  // e.g. Alt+F4 while drawing: drawing ends, the overlay stays (not under the colour dialog)
      if (drawing && !in_dialog) leave();
      return 0;
    case WM_DESTROY: {  // destroyed from outside: forget it (marks drop off the screen; the recording goes on)
      KillTimer(h, kFollowTimer);
      KillTimer(h, kCaretTimer);
      if (GetCapture() == h) ReleaseCapture();
      overlay = nullptr;
      visible = false;
      if (!drawing) return 0;
      // Drawing ends with it: the marks are finished and sent, the toolbar hides, and the REC bar hears of it.
      if (ann.busy()) ann.release(pf(cursor.x, cursor.y));
      ann.commit_text();
      if (slider_drag) end_slider();
      ui.fonts_open = false;
      drawing = false;
      sync();
      if (toolbar) {
        paint_toolbar_window();
        ShowWindow(toolbar, SW_HIDE);
      }
      const HWND fg = GetForegroundWindow();
      if ((!fg || fg == h || fg == toolbar) && before && IsWindow(before)) SetForegroundWindow(before);
      before = nullptr;
      if (on_left) on_left();
      return 0;
    }
  }
  return DefWindowProcW(h, msg, wp, lp);
}

LRESULT LiveDraw::Impl::toolbar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  // Window px to screen px: the editor's toolbar code works in screen px.
  const int x = GET_X_LPARAM(lp) + mon.l, y = GET_Y_LPARAM(lp) + mon.t;
  switch (msg) {
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_DPICHANGED:
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {  // shown by UpdateLayeredWindowIndirect: nothing to paint here
      PAINTSTRUCT ps;
      BeginPaint(h, &ps);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_SETCURSOR:
      if (LOWORD(lp) != HTCLIENT) break;
      SetCursor(LoadCursorW(nullptr, ui.hover.kind != UiHit::None ? IDC_HAND : IDC_ARROW));
      return TRUE;
    case WM_MOUSEMOVE: {
      if (!tracking_tb) {
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, h, 0};
        tracking_tb = TrackMouseEvent(&tme) != FALSE;
      }
      if (slider_drag) {
        set_slider(set, ui.menu_tool, slider_row, slider_value_at(ui, slider_row, x));
        ann.sync_text_style();
        paint_toolbar_window();
        sync();
        return 0;
      }
      const UiHit hit = hit_ui(ui, set, x, y);
      const int hb = hit.kind == UiHit::Button ? hit.index : -1;
      const bool changed = hb != ui.hover_button || hit.kind != ui.hover.kind || hit.index != ui.hover.index ||
                           hit.row != ui.hover.row;
      ui.hover = hit;
      ui.hover_button = hb;
      if (changed) paint_toolbar_window();
      return 0;
    }
    case WM_MOUSELEAVE:
      tracking_tb = false;
      if (ui.hover.kind != UiHit::None || ui.hover_button >= 0) {
        ui.hover = {};
        ui.hover_button = -1;
        paint_toolbar_window();
      }
      return 0;
    case WM_LBUTTONDOWN:
      if (drawing && !in_dialog) click_ui(x, y);
      return 0;
    case WM_LBUTTONUP:
      end_slider();
      return 0;
    case WM_RBUTTONDOWN:
      right_click();
      return 0;
    case WM_CAPTURECHANGED:
      if (slider_drag && reinterpret_cast<HWND>(lp) != h) {
        slider_drag = false;
        save_tools();
      }
      return 0;
    case WM_MOUSEWHEEL:
      if (ui.fonts_open) {
        scroll_font_list(ui, -GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 3);
        paint_toolbar_window();
      }
      return 0;
    case WM_TIMER:
      if (wp == kAnimTimer) {
        ui.menu_open = ease_out(float(GetTickCount64() - menu_start) / float(kMenuUnrollMs));
        if (ui.menu_open >= 1.0f) {
          ui.menu_open = 1.0f;
          KillTimer(h, kAnimTimer);
        }
        paint_toolbar_window();
      }
      return 0;
    case WM_CLOSE:
      return 0;
    case WM_DESTROY:
      KillTimer(h, kAnimTimer);
      toolbar = nullptr;
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

namespace {

template <LRESULT (LiveDraw::Impl::*Proc)(HWND, UINT, WPARAM, LPARAM), HWND LiveDraw::Impl::*Self>
LRESULT CALLBACK route(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE)
    SetWindowLongPtrW(h, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
  auto* s = reinterpret_cast<LiveDraw::Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (!s || s->*Self != h) return DefWindowProcW(h, msg, wp, lp);
  ++s->depth;  // in_use(): nothing may delete *s until this returns
  const LRESULT r = (s->*Proc)(h, msg, wp, lp);
  --s->depth;
  return r;
}

}  // namespace

void LiveDraw::Impl::set_drawing(bool on) {
  if (on == drawing || !overlay) return;
  if (on) {
    const HWND fg = GetForegroundWindow();
    if (fg != overlay && fg != toolbar) before = fg;
    if (!loaded) {  // the first time in a recording: the editor's tool options, and the Draw tool
      set = load_shot_settings(ini);
      loaded = true;
      ann.set_tool(ShotTool::Draw);
    }
    show_overlay();
    drawing = true;
    set_ex_style();
    flip_background();
    sync();
    if (toolbar) {
      place_toolbar_window();
      SetWindowPos(toolbar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
      raise_rec_bar();  // the bar above the toolbar: it always takes clicks
      paint_toolbar_window();
    }
    SetForegroundWindow(overlay);
    return;
  }
  end_drag();
  commit_text();
  KillTimer(overlay, kCaretTimer);
  if (slider_drag) end_slider();
  ui.fonts_open = false;
  const HWND fg = GetForegroundWindow();
  drawing = false;
  set_ex_style();
  flip_background();
  sync();
  if (toolbar) {
    paint_toolbar_window();  // cleared, for the next time it shows
    ShowWindow(toolbar, SW_HIDE);
  }
  // The keyboard goes back where it was, unless the user has moved on to another window meanwhile; never left on the
  // click-through overlay (it would swallow every key).
  switch (keyboard_after_drawing(fg == overlay || fg == toolbar, before && IsWindow(before))) {
    case KeyboardTo::Before: SetForegroundWindow(before); break;
    case KeyboardTo::Next:
      if (const HWND next = next_foreground({area.l + area.w() / 2, area.t + area.h() / 2})) SetForegroundWindow(next);
      break;
    case KeyboardTo::Stay: break;
  }
  before = nullptr;
}

void LiveDraw::Impl::destroy() {
  if (overlay) {
    KillTimer(overlay, kFollowTimer);
    KillTimer(overlay, kCaretTimer);
    if (GetCapture() == overlay) ReleaseCapture();
    const HWND fg = GetForegroundWindow();
    if (drawing && (fg == overlay || fg == toolbar) && before && IsWindow(before)) SetForegroundWindow(before);
    const HWND o = overlay;
    overlay = nullptr;  // overlay_proc ignores it from here
    DestroyWindow(o);
  }
  if (toolbar) {
    KillTimer(toolbar, kAnimTimer);
    if (GetCapture() == toolbar) ReleaseCapture();
    const HWND t = toolbar;
    toolbar = nullptr;
    DestroyWindow(t);
  }
  rt.Reset();
  dib.free();
  tdib.free();
  tgfx.reset();
  tg_w = tg_h = 0;
  drawing = shown = visible = false;
  slider_drag = false;
  before = nullptr;
}

LiveDraw::LiveDraw() : impl_(std::make_unique<Impl>()) {}

LiveDraw::~LiveDraw() { destroy(); }

bool LiveDraw::create(const CaptureTarget& t, ThemeId theme, const std::wstring& ini, Sink sink) {
  destroy();
  std::function<void()> left = std::move(impl_->on_left);
  impl_ = std::make_unique<Impl>();  // a fresh document and state for each recording
  Impl& s = *impl_;
  s.on_left = std::move(left);
  s.target = t;
  s.pal = palette_for(theme);
  s.ini = ini;
  s.sink = std::move(sink);
  s.animate = animations_on();
  if (!register_class(kOverlayClass, route<&Impl::overlay_proc, &Impl::overlay>) ||
      !register_class(kToolbarClass, route<&Impl::toolbar_proc, &Impl::toolbar>))
    return false;
  s.area = s.wanted();
  if (empty(s.area)) s.area = t.rect;  // a minimised window: placed on the first tick it shows
  if (empty(s.area)) return false;
  const HINSTANCE inst = GetModuleHandleW(nullptr);
  constexpr DWORD kEx = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
  s.overlay = CreateWindowExW(kEx | WS_EX_TRANSPARENT, kOverlayClass, L"javil", WS_POPUP, s.area.l, s.area.t,
                              s.area.w(), s.area.h(), nullptr, nullptr, inst, &s);
  // The toolbar starts on the area's monitor; set_drawing moves it to the REC bar's.
  const POINT p{s.area.l + s.area.w() / 2, s.area.b - 1};
  const RectI m = monitor_rect(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), nullptr);
  if (s.overlay && !empty(m))
    s.toolbar = CreateWindowExW(kEx, kToolbarClass, L"javil", WS_POPUP, m.l, m.t, m.w(), m.h(), nullptr, nullptr,
                                inst, &s);
  // Shown only when excluded from capture (else the video would hold the marks twice, or the toolbar) and drawable.
  const bool ok = s.overlay && s.toolbar && SetWindowDisplayAffinity(s.overlay, WDA_EXCLUDEFROMCAPTURE) &&
                  SetWindowDisplayAffinity(s.toolbar, WDA_EXCLUDEFROMCAPTURE) && s.make_target() &&
                  s.dib.make(s.area.w(), s.area.h());
  if (!ok) {
    destroy();
    return false;
  }
  s.full = true;
  s.repaint(true);
  return true;
}

bool LiveDraw::drawing() const { return impl_->drawing; }

bool LiveDraw::in_dialog() const { return impl_->in_dialog; }

void LiveDraw::set_drawing(bool on) { impl_->set_drawing(on); }

void LiveDraw::on_left(std::function<void()> cb) { impl_->on_left = std::move(cb); }

void LiveDraw::finish() {
  Impl& s = *impl_;
  if (s.dialog) PostMessageW(s.dialog, WM_COMMAND, IDCANCEL, 0);
  s.commit_text();
  s.sync(true);
}

bool LiveDraw::in_use() const { return impl_->depth > 0; }

void LiveDraw::destroy() { impl_->destroy(); }

HWND LiveDraw::overlay() const { return impl_->overlay; }

}  // namespace javil
