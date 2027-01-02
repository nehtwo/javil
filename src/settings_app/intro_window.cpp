#include "settings_app/intro_window.h"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/art_motion.h"
#include "core/dither.h"
#include "core/gabriel.h"
#include "core/intro_logic.h"
#include "core/ipc.h"
#include "core/settings.h"
#include "settings_app/intro_view.h"
#include "settings_app/backdrop_art.h"
#include "ui/gfx.h"
#include "ui/widgets.h"
#include "ui/window_sight.h"

namespace javil {
namespace {

constexpr UINT_PTR kFrameTimer = 1;  // ~60 fps, only while something moves
constexpr UINT_PTR kQuoteTimer = 2;  // a new quote every kIntroQuoteMs
constexpr double kWordsMs = 1600;    // new words have been written by then
constexpr UINT_PTR kArtTimer = 3;    // ArtMotion::kFrameMs, while the picture moves

struct Intro {
  HWND hwnd = nullptr;
  Gfx gfx;
  float scale = 1.0f;
  IntroScene scene = IntroScene::Arch;
  IntroView v;
  IntroGeometry g;
  ULONGLONG start = 0, last = 0, quote_start = 0, zoom_start = 0;
  double art_s = 0;        // how long the picture has been moving, in seconds
  ULONGLONG art_tick = 0;  // GetTickCount64 at its last frame
  ULONGLONG looked = 0;    // and when it was last made sure that the window can be seen
  bool seen = true;
  bool hovered = false;
  TabletPress press;  // the Dust scene's slab
  bool tracking_leave = false;
  bool inside = false;  // the pointer, anywhere in the window: the Light follows it
  bool frames_on = false;
  uint32_t rng = 0;
  IntroResult result = IntroResult::Quit;
};

Intro* g_intro = nullptr;

uint32_t next_random(uint32_t& s) {  // xorshift32
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

const ToneMap* art_of(IntroScene s) { return s == IntroScene::Dust ? dust_art() : backdrop_art(); }

void relayout(Intro& a) {
  RECT rc{};
  GetClientRect(a.hwnd, &rc);
  a.g = intro_geometry(rc.right, rc.bottom, a.scale, art_of(a.scene), a.scene);
}

void tick(Intro& a) {
  const ULONGLONG now = GetTickCount64();
  const int dt = int(std::min<ULONGLONG>(now - a.last, 250));
  a.last = now;
  a.v.ms = int64_t(now - a.start);
  a.v.quote_ms = int64_t(now - a.quote_start);
  if (a.v.zooming) a.v.zoom_ms = int64_t(now - a.zoom_start);
  const bool lit = a.press.chosen || (a.hovered && !a.v.zooming);  // a chosen slab stays dark as it opens
  a.v.hover = approach_hover(a.v.hover, lit && intro_loaded(a.v, a.g), dt);
  a.press.step(a.hovered, dt, a.v.animate);
  a.v.press = a.press.amount;
  a.v.light = approach_hover(a.v.light, a.inside && a.scene == IntroScene::Light, dt);
}

// The picture's next moment. It holds still while nobody can see it, and for good once the zoom begins.
void move_art(Intro& a) {
  if (a.v.zooming) {
    KillTimer(a.hwnd, kArtTimer);
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (now - a.looked >= 1000) {
    a.looked = now;
    a.seen = !IsIconic(a.hwnd) && !behind_windows(a.hwnd, {0, 0, a.g.w, a.g.h});
  }
  const ULONGLONG gone = std::min<ULONGLONG>(now - a.art_tick, 2 * ArtMotion::kFrameMs);
  a.art_tick = now;
  if (!a.seen) return;
  a.art_s += double(gone) / 1000.0;
  move_intro_art(a.g, a.art_s);
  tick(a);
  InvalidateRect(a.hwnd, nullptr, FALSE);
}

bool needs_frames(const Intro& a) {
  const IntroView& v = a.v;
  if (v.zooming || v.ms < std::max<int64_t>(kIntroLoadMs + kIntroOnwardMs, std::llround(kPlateOpen * 1000))) return true;
  if (v.quote_ms < kWordsMs) return true;
  const bool settling = v.hover != (a.hovered ? 1.0f : 0.0f) || a.press.moving(a.hovered) || a.press.chosen;
  return settling || (a.scene == IntroScene::Light && v.light != (a.inside ? 1.0f : 0.0f));
}

void ensure_frames(Intro& a) {
  if (a.frames_on || !needs_frames(a)) return;
  a.last = GetTickCount64();
  SetTimer(a.hwnd, kFrameTimer, 15, nullptr);
  a.frames_on = true;
}

void redraw(Intro& a) { InvalidateRect(a.hwnd, nullptr, FALSE); }

void new_quote(Intro& a) {
  a.v.quote = next_quote(a.v.quote, int(gabriel_quotes().size()), next_random(a.rng));
  a.quote_start = GetTickCount64();
  a.v.quote_ms = 0;
  SetTimer(a.hwnd, kQuoteTimer, kIntroQuoteMs, nullptr);  // restarts the 7 s count
  ensure_frames(a);
  redraw(a);
}

void start_zoom(Intro& a) {
  if (a.v.zooming || !intro_loaded(a.v, a.g)) return;
  KillTimer(a.hwnd, kQuoteTimer);
  a.v.zooming = true;
  a.zoom_start = GetTickCount64();
  if (!a.v.animate) a.zoom_start -= a.g.plate ? ULONGLONG(kPlateMelt * 1000) : kIntroZoomMs;  // straight to the wordmark alone
  a.v.zoom_ms = int64_t(GetTickCount64() - a.zoom_start);
  ensure_frames(a);
  redraw(a);
}

// Onward by click or key: the button at once, the slab once it has sunk into the stone.
void choose_onward(Intro& a) {
  if (a.v.zooming || !intro_loaded(a.v, a.g)) return;
  if (a.scene != IntroScene::Dust) return start_zoom(a);
  a.press.choose();
  ensure_frames(a);
}

void finish(Intro& a, IntroResult r) {
  a.result = r;
  DestroyWindow(a.hwnd);
}

// The pointer is at (x, y), or gone: the Light's own light goes with it.
void point_light(Intro& a, bool inside, int x, int y) {
  if (a.scene != IntroScene::Light) return;
  if (inside && (!a.inside || x != a.v.light_x || y != a.v.light_y)) {
    a.v.light_x = x;
    a.v.light_y = y;
    redraw(a);
  }
  a.inside = inside;
  ensure_frames(a);
}

// Where the picture can be dragged the pointer is not in the client area, and leaving that has a message of its own.
void watch_leave(HWND hwnd, DWORD where) {
  TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE | where, hwnd, 0};
  TrackMouseEvent(&tme);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Intro* ap = g_intro;
  if (!ap || !ap->hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
  Intro& a = *ap;
  switch (msg) {
    case WM_NCHITTEST: {
      // The picture moves the window; the button and the quote take clicks.
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd, &pt);
      if (hit_intro_button(a.v, a.g, pt.x, pt.y) || hit_intro_quote(a.v, a.g, pt.x, pt.y)) return HTCLIENT;
      return a.v.zooming ? HTCLIENT : HTCAPTION;
    }
    case WM_NCLBUTTONDBLCLK:
      if (wp == HTCAPTION) return 0;
      break;
    case WM_SYSCOMMAND:
      if ((wp & 0xFFF0) == SC_KEYMENU || (wp & 0xFFF0) == SC_MAXIMIZE) return 0;
      break;
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        const bool hand = hit_intro_button(a.v, a.g, pt.x, pt.y) || hit_intro_quote(a.v, a.g, pt.x, pt.y);
        SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
        return TRUE;
      }
      break;
    case WM_MOUSEMOVE: {
      if (!a.tracking_leave) {
        watch_leave(hwnd, 0);
        a.tracking_leave = true;
      }
      point_light(a, true, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      const bool over = hit_intro_button(a.v, a.g, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      if (over != a.hovered) {
        a.hovered = over;
        ensure_frames(a);
      }
      return 0;
    }
    case WM_NCMOUSELEAVE:
      point_light(a, false, 0, 0);
      return 0;
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
      if (msg == WM_MOUSELEAVE) {
        a.tracking_leave = false;
        point_light(a, false, 0, 0);
      } else if (a.scene == IntroScene::Light) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        if (!a.inside) watch_leave(hwnd, TME_NONCLIENT);
        point_light(a, true, pt.x, pt.y);
      }
      if (a.hovered) {
        a.hovered = false;
        ensure_frames(a);
      }
      return 0;
    case WM_LBUTTONDOWN: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      if (hit_intro_button(a.v, a.g, x, y)) {
        if (a.scene == IntroScene::Dust) {
          a.hovered = true;
          a.press.down();
          SetCapture(hwnd);
          ensure_frames(a);
        } else {
          start_zoom(a);
        }
      } else if (hit_intro_quote(a.v, a.g, x, y)) {
        new_quote(a);
      }
      return 0;
    }
    case WM_LBUTTONUP:
      if (a.press.held) {
        a.press.up(hit_intro_button(a.v, a.g, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)));
        ReleaseCapture();
        ensure_frames(a);
      }
      return 0;
    case WM_CAPTURECHANGED:
      a.press.up(false);  // nothing left to do after a release; lost to another window, it springs back
      ensure_frames(a);
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) finish(a, IntroResult::OpenSettings);
      else if (wp == VK_RETURN || wp == VK_SPACE) choose_onward(a);
      return 0;
    case WM_SYSKEYDOWN:
      if (wp == VK_F4) {
        finish(a, IntroResult::Quit);
        return 0;
      }
      break;
    case WM_CLOSE:
      finish(a, IntroResult::Quit);
      return 0;
    case WM_TIMER:
      if (wp == kFrameTimer) {
        tick(a);
        if (a.press.go()) start_zoom(a);
        redraw(a);
        if (intro_finished(a.v, a.g)) {
          finish(a, IntroResult::OpenSettings);
        } else if (!needs_frames(a)) {
          KillTimer(hwnd, kFrameTimer);
          a.frames_on = false;
        }
      } else if (wp == kQuoteTimer) {
        tick(a);
        if (!a.v.zooming) new_quote(a);
      } else if (wp == kArtTimer) {
        move_art(a);
      }
      return 0;
    case WM_SIZE:
      a.gfx.resize(LOWORD(lp), HIWORD(lp));
      relayout(a);
      redraw(a);
      return 0;
    case WM_DPICHANGED: {
      a.scale = float(HIWORD(wp)) / 96.0f;
      const RECT* r = reinterpret_cast<const RECT*>(lp);
      MONITORINFO mi{};
      mi.cbSize = sizeof mi;
      GetMonitorInfoW(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST), &mi);
      const Size sz = intro_size({int(mi.rcWork.right - mi.rcWork.left), int(mi.rcWork.bottom - mi.rcWork.top)}, a.scale, a.scene);
      a.gfx.set_scale(a.scale);
      SetWindowPos(hwnd, nullptr, r->left, r->top, sz.w, sz.h, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd, &ps);
      a.gfx.begin();
      paint_intro(a.gfx, a.v, a.g);
      const HRESULT hr = a.gfx.end();
      EndPaint(hwnd, &ps);
      if (hr == D2DERR_RECREATE_TARGET) redraw(a);
      return 0;
    }
    case WM_DESTROY:
      KillTimer(hwnd, kFrameTimer);
      KillTimer(hwnd, kQuoteTimer);
      KillTimer(hwnd, kArtTimer);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

IntroResult run_window(Intro& a) {
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                           GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
  wc.hIconSm = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  wc.lpszClassName = kIntroClass;
  if (!RegisterClassExW(&wc)) return IntroResult::OpenSettings;  // no intro, but still Settings

  a.v.theme = load_settings(settings_path()).theme;  // the default theme on a first run
  a.v.animate = animations_on();
  a.rng = uint32_t(GetTickCount64()) ^ (GetCurrentProcessId() * 2654435761u) ^ 0x9E3779B9u;
  if (a.rng == 0) a.rng = 1;
  a.v.quote = next_quote(-1, int(gabriel_quotes().size()), next_random(a.rng));

  // Created hidden on the cursor's monitor so GetDpiForWindow gives its scale, then sized and centred.
  POINT cursor{};
  GetCursorPos(&cursor);
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
  const RECT work = mi.rcWork;
  HWND hwnd = CreateWindowExW(0, kIntroClass, L"javil", WS_POPUP | WS_MINIMIZEBOX, work.left, work.top, 1, 1, nullptr,
                              nullptr, inst, nullptr);
  if (!hwnd) return IntroResult::OpenSettings;
  a.hwnd = hwnd;
  a.scale = float(GetDpiForWindow(hwnd)) / 96.0f;
  const Size sz = intro_size({int(work.right - work.left), int(work.bottom - work.top)}, a.scale, a.scene);
  SetWindowPos(hwnd, nullptr, work.left + (work.right - work.left - sz.w) / 2,
               work.top + (work.bottom - work.top - sz.h) / 2, sz.w, sz.h, SWP_NOZORDER | SWP_NOACTIVATE);
  if (!a.gfx.init_hwnd(hwnd)) {
    DestroyWindow(hwnd);
    return IntroResult::OpenSettings;
  }
  a.gfx.set_scale(a.scale);
  relayout(a);
  a.start = a.last = a.quote_start = GetTickCount64();
  a.v.quote_ms = IntroView::kQuoteSettled;  // the first quote is simply there
  a.quote_start -= ULONGLONG(kIntroQuoteFadeMs);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  if (a.scene != IntroScene::Dust) SetTimer(hwnd, kQuoteTimer, kIntroQuoteMs, nullptr);  // that one keeps its quote
  if (a.scene != IntroScene::Dust && a.v.animate) {
    a.art_tick = a.looked = GetTickCount64();
    SetTimer(hwnd, kArtTimer, ArtMotion::kFrameMs, nullptr);
  }
  ensure_frames(a);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  UnregisterClassW(kIntroClass, inst);
  return a.result;
}

}  // namespace

IntroResult run_intro(IntroScene scene) {
  Intro intro;  // its Gfx is released here, before the Settings window creates its own
  intro.scene = scene;
  g_intro = &intro;
  const IntroResult r = run_window(intro);
  g_intro = nullptr;
  return r;
}

bool render_intro_png(const std::wstring& path, ThemeId theme, float scale, int64_t ms, float hover, int64_t zoom_ms,
                      int quote, IntroScene scene, float press, Size work) {
  if (work.w <= 0 || work.h <= 0) work = {int(std::lround(1920.0 * scale)), int(std::lround(1040.0 * scale))};
  const Size sz = intro_size(work, scale, scene);
  IntroView v;
  v.theme = theme;
  v.ms = ms;
  v.hover = std::clamp(hover, 0.0f, 1.0f);
  v.press = std::clamp(press, 0.0f, 1.0f);
  v.quote = std::clamp(quote, 0, int(gabriel_quotes().size()) - 1);
  v.zooming = zoom_ms >= 0;
  v.zoom_ms = std::max<int64_t>(zoom_ms, 0);
  IntroGeometry g = intro_geometry(sz.w, sz.h, scale, art_of(scene), scene);
  move_intro_art(g, double(ms) / 1000.0);
  Gfx gfx;
  if (!gfx.init_wic(UINT(sz.w), UINT(sz.h))) return false;
  gfx.set_scale(scale);
  gfx.set_aliased_text(true);
  gfx.begin();
  paint_intro(gfx, v, g);
  if (FAILED(gfx.end())) return false;
  return gfx.save_png(path);
}

}  // namespace javil
