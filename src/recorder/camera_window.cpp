// The on-screen camera window.
//
// One layered (alpha 255) topmost tool window that never activates. WS_EX_LAYERED | WS_EX_TRANSPARENT makes it
// transparent to the mouse across processes; WM_NCHITTEST answers HTTRANSPARENT as well. Placed in physical pixels
// (the process is per-monitor DPI aware) over the rectangle the compositor draws the camera into:
//  - Region, Desktop, FullScreen: camera_rect of even_rect(target.rect), the recorded canvas, at the target's origin.
//  - Window: camera_rect of the window's DWMWA_EXTENDED_FRAME_BOUNDS (the captured content), read on each tick, so
//    it follows the window as it moves or resizes.
// A 33 ms timer polls the camera: a new frame is drawn (camera_crop of it, scaled to the whole window, linear like
// the video), and the window moves only when its rectangle changed. It is shown and moved without changing its place
// in the z-order, so the control bar, raised when it is shown, stays above it.
#include "recorder/camera_window.h"

#include <windows.h>
#include <dwmapi.h>

#include "core/camera_logic.h"
#include "core/selection.h"
#include "media/camera.h"
#include "ui/gfx.h"

namespace javil {

namespace {

constexpr wchar_t kCameraClass[] = L"javil.session.camera";
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT kTickMs = 33;

bool register_class(WNDPROC proc) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpfnWndProc = proc;
  wc.lpszClassName = kCameraClass;
  return RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

struct CameraWindow::Impl {
  const Camera* cam = nullptr;
  CaptureTarget target{};
  CameraAspect aspect = CameraAspect::Wide;
  CameraSize size = CameraSize::Medium;
  CameraCorner corner = CameraCorner::BottomRight;
  HWND hwnd = nullptr;
  Gfx gfx;
  CameraFrame frame;  // the newest frame drawn; kept for WM_PAINT
  RectI rect{};       // where the window is, screen px
  bool visible = false;

  // Where the window belongs now, screen px; empty when it should be hidden.
  RectI wanted() const {
    RectI content{};
    if (target.mode == CaptureMode::Window) {
      const HWND w = reinterpret_cast<HWND>(target.hwnd);
      RECT r{};
      if (!IsWindow(w) || IsIconic(w) || FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))
        return {};
      content = {r.left, r.top, r.right, r.bottom};
    } else {
      content = even_rect(target.rect);
    }
    const RectI c = camera_rect({content.w(), content.h()}, aspect, size, corner);
    if (c.w() <= 0 || c.h() <= 0) return {};
    return {content.l + c.l, content.t + c.t, content.l + c.r, content.t + c.b};
  }

  void set_visible(bool on) {
    if (on == visible) return;
    visible = on;
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | (on ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
  }

  // Once the camera fails it is gone for this recording (the video drops it too): hidden for good.
  void tick() {
    if (FAILED(cam->status())) {
      KillTimer(hwnd, kTickTimer);
      set_visible(false);
      return;
    }
    if (cam->latest(frame)) InvalidateRect(hwnd, nullptr, FALSE);
    const RectI r = wanted();
    const bool on = frame.seq != 0 && r.w() > 0 && r.h() > 0;
    if (on && r != rect) {
      SetWindowPos(hwnd, nullptr, r.l, r.t, r.w(), r.h(), SWP_NOZORDER | SWP_NOACTIVATE);
      if (r.w() != rect.w() || r.h() != rect.h()) gfx.resize(UINT(r.w()), UINT(r.h()));
      rect = r;
      InvalidateRect(hwnd, nullptr, FALSE);
    }
    set_visible(on);
  }

  void paint() {
    gfx.begin();
    if (frame.seq != 0)
      gfx.video_frame(0, frame.w, frame.h, frame.px, camera_crop({frame.w, frame.h}, aspect),
                      {0, 0, rect.w(), rect.h()});
    gfx.end();
  }
};

namespace {

LRESULT CALLBACK camera_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE)
    SetWindowLongPtrW(h, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
  auto* s = reinterpret_cast<CameraWindow::Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (!s || s->hwnd != h) return DefWindowProcW(h, msg, wp, lp);
  switch (msg) {
    case WM_NCHITTEST:
      return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_DPICHANGED:
      return 0;  // physical px: keep the size and place it was given
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(h, &ps);
      s->paint();
      EndPaint(h, &ps);
      return 0;
    }
    case WM_TIMER:
      if (wp == kTickTimer) s->tick();
      return 0;
    case WM_DESTROY:  // destroyed from outside: only forget it, the recording goes on
      KillTimer(h, kTickTimer);
      s->hwnd = nullptr;
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace

CameraWindow::CameraWindow() : impl_(std::make_unique<Impl>()) {}

CameraWindow::~CameraWindow() { destroy(); }

void CameraWindow::create(const CaptureTarget& t, const Settings& s, const Camera& cam) {
  destroy();
  Impl& w = *impl_;
  w.cam = &cam;
  w.target = t;
  w.aspect = s.camera_aspect;
  w.size = s.camera_size;
  w.corner = s.camera_corner;
  w.frame = {};
  w.visible = false;
  if (!register_class(camera_proc)) return;
  RectI r = w.wanted();
  if (r.w() <= 0 || r.h() <= 0) r = {t.rect.l, t.rect.t, t.rect.l + 1, t.rect.t + 1};  // placed on the first tick
  w.rect = r;
  constexpr DWORD kEx = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
  w.hwnd = CreateWindowExW(kEx, kCameraClass, L"javil", WS_POPUP, r.l, r.t, r.w(), r.h(), nullptr, nullptr,
                           GetModuleHandleW(nullptr), &w);
  if (!w.hwnd) return;
  // Shown only when excluded from capture (else the video would hold the camera twice) and drawable.
  if (!SetLayeredWindowAttributes(w.hwnd, 0, 255, LWA_ALPHA) ||
      !SetWindowDisplayAffinity(w.hwnd, WDA_EXCLUDEFROMCAPTURE) || !w.gfx.init_hwnd(w.hwnd))
    destroy();
}

void CameraWindow::show() {
  Impl& w = *impl_;
  if (!w.hwnd || !w.cam) return;
  SetTimer(w.hwnd, kTickTimer, kTickMs, nullptr);
  w.tick();
}

void CameraWindow::destroy() {
  Impl& w = *impl_;
  if (!w.hwnd) return;
  KillTimer(w.hwnd, kTickTimer);
  const HWND h = w.hwnd;
  w.hwnd = nullptr;  // camera_proc ignores it from here
  DestroyWindow(h);
  w.visible = false;
}

}  // namespace javil
