// The recording border and control bar.
//
//  - border: one topmost window over the target grown by 2px on each side, shaped with SetWindowRgn to the 2px ring
//    and filled with `highlight`. Layered and transparent to the mouse, so clicks on it reach the app underneath.
//  - bar: a Gfx-drawn topmost tool window that never activates. `dither` fill and `base` bold text like the picker's
//    mode bar; `[ STOP ]` inverts to `highlight` on hover and stops on a release inside it. With drawing offered,
//    `[ DRAW ]` before it does the same and toggles drawing, and stays inverted while drawing. The dot is drawn as an
//    aliased disc (IBM Plex Mono has no U+25CF); its place is kept while it blinks off, so the text never shifts.
//    The dot blinks at 1 Hz (500 ms on, 500 ms off; steady when animations are off). A one-shot timer re-armed for
//    the next 500 ms step (the next whole second when steady) is the only redraw; the clock text changes on whole
//    seconds, which fall on those steps.
//    Closing or destroying the bar from outside stops the recording, so it is never left running without its Stop.
//  - live drawing (LiveDraw): the overlay over the recorded area and its toolbar, under the bar, which is raised over
//    them whenever the overlay shows or drawing toggles. The overlay and the recording's marks layer are made ready
//    the first time drawing turns on; a marks layer that cannot be made withdraws [ DRAW ]. Every stop finishes
//    drawing first.
#include "recorder/session_ui.h"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "core/selection.h"
#include "core/session_logic.h"
#include "ui/gfx.h"
#include "ui/widgets.h"  // animations_on

namespace javil {

namespace {

constexpr wchar_t kBorderClass[] = L"javil.session.border";
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT_PTR kMarkedTimer = 2;
constexpr UINT kMarkedMs = 1500;

int S(int v, float scale) { return int(std::lround(double(v) * double(scale))); }

TextStyle bar_style(float s) { return {14.0f * s, true, TextStyle::Left}; }

// The monitor the bar belongs to: the one under the bottom centre of `r`, else the nearest one.
RectI monitor_for(const RectI& r) {
  POINT p{r.l + r.w() / 2, r.b - 1};
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  if (GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi))
    return {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
  return r;
}

// Created hidden and excluded from capture, or nullptr.
HWND make_window(const wchar_t* cls, DWORD ex, RectI r, void* self) {
  HWND h = CreateWindowExW(ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls, L"javil", WS_POPUP, r.l,
                           r.t, std::max(r.w(), 1), std::max(r.h(), 1), nullptr, nullptr, GetModuleHandleW(nullptr),
                           self);
  if (h && !SetWindowDisplayAffinity(h, WDA_EXCLUDEFROMCAPTURE)) {
    DestroyWindow(h);
    return nullptr;
  }
  return h;
}

}  // namespace

struct SessionUi::Impl {
  Palette pal{};
  CaptureTarget target{};
  std::function<void()> on_stop;
  HWND border = nullptr;
  HWND bar = nullptr;
  HBRUSH highlight_brush = nullptr;
  Gfx gfx;
  float scale = 1.0f;
  RectI bar_rect{0, 0, 0, 0};  // screen px
  RectI monitor{0, 0, 0, 0};
  RectI stop_rect{0, 0, 0, 0};  // bar-local
  std::wstring label;           // `REC 00:42`
  ULONGLONG marked_until = 0;   // GetTickCount64: MARKED stands in the label's place
  bool hover = false, pressed = false, tracking = false;
  int64_t qpc_start = 0, qpc_freq = 1;
  bool shown = false;
  // Drawing while recording: offered once LiveDraw is created; [ DRAW ] is hit-tested like [ STOP ].
  LiveDraw live;
  bool draw_offered = false;
  bool draw_withdrawn = false;  // offered, then taken away mid-recording: its place stays blank
  RectI draw_rect{0, 0, 0, 0};  // bar-local
  bool draw_hover = false, draw_pressed = false;
  std::function<bool()> enable_marks;  // the first time drawing turns on
  bool marks_ready = false;

  int64_t elapsed_ms() const {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return (now.QuadPart - qpc_start) * 1000 / qpc_freq;
  }
  // `[ DRAW ]` when offered, `[ STOP ]` and the text before them, with the dot's place in front.
  std::wstring draw_part() const { return control_bar_draw_part(draw_offered, draw_withdrawn); }
  std::wstring text() const { return label + L"  " + draw_part() + control_bar_stop_label(); }
  int dot_size() const { return S(8, scale); }
  int text_x() const { return S(12, scale) + dot_size() + S(8, scale); }

  // The bar back over the topmost windows (the overlay and toolbar): it always takes clicks.
  void raise_bar() {
    if (bar && shown) SetWindowPos(bar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  void finish_drawing() {
    if (draw_offered) live.finish();
  }
  // Every stop: drawing is finished first (text being typed is committed into the recording).
  void stop() {
    finish_drawing();
    if (on_stop) on_stop();
  }
  void toggle_drawing() {
    // Not while the colour dialog's modal loop runs: drawing ending under it would leave the overlay to get the
    // keyboard back when the dialog closes.
    if (!draw_offered || !shown || live.in_dialog()) return;
    const bool on = !live.drawing();
    if (on && !marks_ready) {  // the recording's marks layer, made now rather than for every recording
      if (enable_marks && !enable_marks()) {
        withdraw_drawing();  // nothing was drawn into the recording: no warning
        return;
      }
      marks_ready = true;
    }
    live.set_drawing(on);
    raise_bar();
    if (bar) InvalidateRect(bar, nullptr, FALSE);
  }
  // Drawing is no longer offered: the LiveDraw windows go and `[ DRAW ]` is blanked out. The bar keeps its size and
  // place, so `[ STOP ]` does not slide under a cursor that is still over where `[ DRAW ]` was.
  void withdraw_drawing() {
    live.destroy();
    draw_offered = false;
    draw_withdrawn = true;
    draw_hover = draw_pressed = false;
    draw_rect = {0, 0, 0, 0};
    if (bar) {
      layout();
      InvalidateRect(bar, nullptr, FALSE);
    }
  }

  void layout();
  void paint();
  void tick();
  LRESULT bar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
};

namespace {

LRESULT CALLBACK border_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  auto* s = reinterpret_cast<SessionUi::Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  switch (msg) {
    case WM_NCCREATE:
      SetWindowLongPtrW(h, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
      break;
    case WM_NCHITTEST:
      return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_DPICHANGED:
      return 0;  // physical px: keep the size and place it was given
    case WM_DESTROY:
      if (s && s->border == h) s->border = nullptr;  // closed from outside: no dangling handle
      break;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      if (s) FillRect(dc, &rc, s->highlight_brush);
      EndPaint(h, &ps);
      return 0;
    }
  }
  return DefWindowProcW(h, msg, wp, lp);
}

LRESULT CALLBACK bar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE)
    SetWindowLongPtrW(h, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
  auto* s = reinterpret_cast<SessionUi::Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (!s || s->bar != h) return DefWindowProcW(h, msg, wp, lp);
  return s->bar_proc(h, msg, wp, lp);
}

// Shapes `border` (w x h) to a `bw`-px ring. False when any step fails (the window keeps its old shape then).
bool shape_as_ring(HWND border, int w, int h, int bw) {
  HRGN ring = CreateRectRgn(0, 0, w, h);
  HRGN hole = CreateRectRgn(bw, bw, w - bw, h - bw);
  bool ok = ring && hole && CombineRgn(ring, ring, hole, RGN_DIFF) >= SIMPLEREGION;
  if (hole) DeleteObject(hole);
  if (ok) ok = SetWindowRgn(border, ring, FALSE) != 0;  // on success the system owns `ring`
  if (!ok && ring) DeleteObject(ring);
  return ok;
}

bool register_classes() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpfnWndProc = border_proc;
  wc.lpszClassName = kBorderClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  wc.lpfnWndProc = bar_proc;
  wc.lpszClassName = kRecBarClass;
  return RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

// Sizes the bar for the current label and places it by control_bar_position.
void SessionUi::Impl::layout() {
  const std::wstring t = text();
  const Size m = gfx.measure(t, bar_style(scale));
  const Size size{text_x() + m.w + S(12, scale), S(28, scale)};
  // Clear of the border around a region; a window or screen has none.
  const bool framed = border != nullptr;
  const int bw = framed ? S(2, scale) : 0;
  const RectI around{target.rect.l - bw, target.rect.t - bw, target.rect.r + bw, target.rect.b + bw};
  const PointI at = control_bar_position(around, size, monitor, S(8, scale));
  const RectI r{at.x, at.y, at.x + size.w, at.y + size.h};
  const int before = gfx.measure(label + L"  " + draw_part(), bar_style(scale)).w;
  const int stop_w = gfx.measure(control_bar_stop_label(), bar_style(scale)).w;
  stop_rect = {text_x() + before - S(4, scale), 0, text_x() + before + stop_w + S(4, scale), size.h};
  if (draw_offered) {
    const int before_draw = gfx.measure(label + L"  ", bar_style(scale)).w;
    const int draw_w = gfx.measure(control_bar_draw_label(), bar_style(scale)).w;
    draw_rect = {text_x() + before_draw - S(4, scale), 0, text_x() + before_draw + draw_w + S(4, scale), size.h};
  }
  if (r != bar_rect) {
    SetWindowPos(bar, nullptr, r.l, r.t, r.w(), r.h(), SWP_NOZORDER | SWP_NOACTIVATE);
    if (r.w() != bar_rect.w() || r.h() != bar_rect.h()) gfx.resize(UINT(r.w()), UINT(r.h()));
    bar_rect = r;
  }
}

void SessionUi::Impl::paint() {
  const RectI r{0, 0, bar_rect.w(), bar_rect.h()};
  const int64_t ms = elapsed_ms();
  gfx.begin();
  gfx.fill(r, pal.dither);
  if (rec_dot_on(ms, animations_on())) {  // an aliased disc, row by row on whole pixels
    const int d = dot_size(), x0 = S(12, scale), y0 = (r.h() - d) / 2;
    const double rad = d / 2.0;
    for (int y = 0; y < d; ++y) {
      const double dy = y + 0.5 - rad;
      const int half = int(std::lround(std::sqrt(std::max(0.0, rad * rad - dy * dy))));
      const int cx = x0 + d / 2;
      gfx.fill({cx - half, y0 + y, cx + half, y0 + y + 1}, pal.base);
    }
  }
  const bool marked = GetTickCount64() < marked_until;  // over text()'s own width: [ STOP ] never moves
  gfx.text((marked ? control_bar_marked(label) : label) + L"  " + draw_part() + control_bar_stop_label(), {text_x(), 0, r.r, r.b}, pal.base,
           bar_style(scale));
  if (hover || pressed) {  // `[ STOP ]` inverts
    gfx.fill(stop_rect, pal.highlight);
    gfx.text(control_bar_stop_label(), {stop_rect.l + S(4, scale), 0, stop_rect.r, r.b}, pal.base,
             bar_style(scale));
  }
  if (draw_offered && (draw_hover || draw_pressed || live.drawing())) {  // `[ DRAW ]` too, and while drawing
    gfx.fill(draw_rect, pal.highlight);
    gfx.text(control_bar_draw_label(), {draw_rect.l + S(4, scale), 0, draw_rect.r, r.b}, pal.base,
             bar_style(scale));
  }
  gfx.end();
}

void SessionUi::Impl::tick() {
  const int64_t ms = elapsed_ms();
  std::wstring next = control_bar_label(ms);
  if (next != label) {
    label = std::move(next);
    layout();  // wider once an hour has passed
  }
  InvalidateRect(bar, nullptr, FALSE);
  SetTimer(bar, kTickTimer, ms_to_next_tick(ms, animations_on()), nullptr);
}

LRESULT SessionUi::Impl::bar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_CLOSE:  // e.g. Alt+F4 or another app closing it: the same as [ STOP ]; destroy() removes the bar
      stop();
      return 0;
    case WM_DESTROY:  // destroyed by anything but destroy() (which detaches first): stop rather than run on without it
      KillTimer(h, kTickTimer);
      bar = nullptr;
      stop();
      return 0;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_DPICHANGED:
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(h, &ps);
      paint();
      EndPaint(h, &ps);
      return 0;
    }
    case WM_TIMER:
      if (wp == kTickTimer) tick();
      if (wp == kMarkedTimer) {
        KillTimer(h, kMarkedTimer);
        InvalidateRect(h, nullptr, FALSE);
      }
      return 0;
    case WM_MOUSEMOVE: {
      if (!tracking) {
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, h, 0};
        tracking = TrackMouseEvent(&tme) != FALSE;
      }
      const PointI p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      const bool over = contains(stop_rect, p);
      const bool over_draw = draw_offered && contains(draw_rect, p);
      if (over != hover || over_draw != draw_hover) {
        hover = over;
        draw_hover = over_draw;
        InvalidateRect(h, nullptr, FALSE);
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      tracking = false;
      if (hover || draw_hover) {
        hover = draw_hover = false;
        InvalidateRect(h, nullptr, FALSE);
      }
      return 0;
    case WM_LBUTTONDOWN: {
      const PointI p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (contains(stop_rect, p)) {
        pressed = true;
        SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
      } else if (draw_offered && contains(draw_rect, p)) {
        draw_pressed = true;
        SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
      }
      return 0;
    }
    case WM_LBUTTONUP: {
      const PointI p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (pressed) {
        pressed = false;
        ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (contains(stop_rect, p)) stop();
      } else if (draw_pressed) {
        draw_pressed = false;
        ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (contains(draw_rect, p)) toggle_drawing();
      }
      return 0;
    }
    case WM_CAPTURECHANGED:
      if (pressed || draw_pressed) {
        pressed = draw_pressed = false;
        InvalidateRect(h, nullptr, FALSE);
      }
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

SessionUi::SessionUi() : impl_(std::make_unique<Impl>()) {}

SessionUi::~SessionUi() { destroy(); }

void SessionUi::create(const CaptureTarget& target, ThemeId theme, std::function<void()> on_stop,
                       SessionDrawing drawing) {
  Impl& s = *impl_;
  s.pal = palette_for(theme);
  s.target = target;
  s.on_stop = std::move(on_stop);
  LARGE_INTEGER f{};
  QueryPerformanceFrequency(&f);
  s.qpc_freq = f.QuadPart;
  if (!register_classes()) return;
  s.monitor = monitor_for(target.rect);

  // The bar first: placed on its monitor so GetDpiForWindow reports that monitor's scale.
  s.bar = make_window(kRecBarClass, 0, {s.monitor.l, s.monitor.t, s.monitor.l + 1, s.monitor.t + 1}, &s);
  if (s.bar) {
    s.scale = float(GetDpiForWindow(s.bar)) / 96.0f;
    s.bar_rect = {s.monitor.l, s.monitor.t, s.monitor.l + 1, s.monitor.t + 1};
    if (s.gfx.init_hwnd(s.bar)) {
      s.label = control_bar_label(0);
      s.layout();
    } else {
      HWND bar = s.bar;
      s.bar = nullptr;  // detached first, so its WM_DESTROY is not taken for a stop
      DestroyWindow(bar);
    }
  }

  if (target.mode == CaptureMode::Region || target.mode == CaptureMode::Desktop) {
    const int bw = S(2, s.scale);
    const RectI r = target.rect;
    const RectI o{r.l - bw, r.t - bw, r.r + bw, r.b + bw};
    s.highlight_brush = CreateSolidBrush(RGB(s.pal.highlight.r, s.pal.highlight.g, s.pal.highlight.b));
    s.border = make_window(kBorderClass, WS_EX_LAYERED | WS_EX_TRANSPARENT, o, &s);
    // Without its ring shape the border would be a solid rectangle over the recorded area: any failure here drops
    // the border (the recording goes on without it).
    if (s.border && !(s.highlight_brush && SetLayeredWindowAttributes(s.border, 0, 255, LWA_ALPHA) &&
                      shape_as_ring(s.border, o.w(), o.h(), bw))) {
      DestroyWindow(s.border);
      s.border = nullptr;
    }
    if (s.bar) s.layout();  // clear of the border
  }

  // Drawing while recording: offered only if LiveDraw can be made (else the bar is exactly as without it).
  if (drawing.enabled && s.live.create(target, theme, drawing.ini, std::move(drawing.sink))) {
    s.draw_offered = true;
    s.enable_marks = std::move(drawing.enable_marks);
    s.live.on_left([&s] {  // Esc or the overlay closing ended drawing: [ DRAW ] is no longer inverted
      s.raise_bar();
      if (s.bar) InvalidateRect(s.bar, nullptr, FALSE);
    });
    if (s.bar) s.layout();  // wider, with [ DRAW ]
  }
}

bool SessionUi::has_bar() const { return impl_->bar != nullptr; }

void SessionUi::show(int64_t qpc_start) {
  Impl& s = *impl_;
  s.qpc_start = qpc_start;
  constexpr UINT kShow = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
  if (s.border) SetWindowPos(s.border, HWND_TOPMOST, 0, 0, 0, 0, kShow);
  // Live drawing's overlay shows the first time drawing turns on, and the bar is raised over it then.
  if (s.bar) {
    SetWindowPos(s.bar, HWND_TOPMOST, 0, 0, 0, 0, kShow);
    s.tick();
  }
  s.shown = true;
}

void SessionUi::toggle_drawing() { impl_->toggle_drawing(); }

void SessionUi::show_marked() {
  Impl& s = *impl_;
  if (!s.bar) return;
  s.marked_until = GetTickCount64() + kMarkedMs;
  SetTimer(s.bar, kMarkedTimer, kMarkedMs + 20, nullptr);
  InvalidateRect(s.bar, nullptr, FALSE);
}

void SessionUi::finish_drawing() { impl_->finish_drawing(); }

bool SessionUi::in_use() const { return impl_->live.in_use(); }

void SessionUi::destroy() {
  Impl& s = *impl_;
  s.live.destroy();  // windows only: safe while its code is on the stack; the keyboard goes back where it was
  if (s.bar) {
    KillTimer(s.bar, kTickTimer);
    KillTimer(s.bar, kMarkedTimer);
    HWND bar = s.bar;
    s.bar = nullptr;  // bar_proc ignores it from here
    DestroyWindow(bar);
  }
  if (s.border) {
    DestroyWindow(s.border);
    s.border = nullptr;
  }
  if (s.highlight_brush) {
    DeleteObject(s.highlight_brush);
    s.highlight_brush = nullptr;
  }
}

}  // namespace javil
