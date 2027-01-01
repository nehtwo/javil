// The picker overlay.
//
// Windows, bottom to top, all topmost tool windows on this one UI thread and excluded from capture:
//  - input: one layered window over the whole virtual desktop at constant alpha 1 (invisible). It takes the
//    keyboard and every mouse event, so clicks inside the cut-out hole still reach the picker instead of the app
//    underneath. Its z-order is locked once shown, so activating it never raises it above the rest.
//  - dots (kDimClass): one per monitor, a per-pixel-alpha bitmap pushed once with UpdateLayeredWindow: a 50% checker
//    of `base` dots at alpha 255, every other pixel alpha 1. Click-through. The hole is cut with SetWindowRgn; the
//    bitmap is never pushed again.
//  - frame: the 2px `highlight` border as four thin solid windows (cheap to move on every mouse move), and the
//    grips as one solid window shaped with SetWindowRgn, shown only while the selection is settled.
//  - pieces: small Gfx-drawn windows: mode bar, size tag, window title tag, [ RECORD ].
// Every window but input answers WM_NCHITTEST with HTTRANSPARENT, so input does all hit-testing.
#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "core/dither.h"
#include "core/failure_log.h"
#include "core/picker_logic.h"
#include "core/theme.h"
#include "recorder/recorder_main.h"
#include "ui/gfx.h"
#include "ui/widgets.h"

namespace javil {

namespace {

constexpr wchar_t kDimClass[] = L"javil.overlay";          // scripts/overlay-latency.ps1 waits for this class
constexpr wchar_t kInputClass[] = L"javil.overlay.input";
constexpr wchar_t kFrameClass[] = L"javil.overlay.frame";
constexpr wchar_t kPieceClass[] = L"javil.overlay.piece";
constexpr const wchar_t* kClasses[] = {kDimClass, kInputClass, kFrameClass, kPieceClass};

bool g_allow_capture = false;

int S(int v, float scale) { return int(std::lround(double(v) * double(scale))); }
bool is_empty(const RectI& r) { return r.w() <= 0 || r.h() <= 0; }
RectI offset(const RectI& r, int dx, int dy) { return {r.l + dx, r.t + dy, r.r + dx, r.b + dy}; }
PointI centre(const RectI& r) { return {r.l + r.w() / 2, r.t + r.h() / 2}; }
bool is_region_mode(CaptureMode m) { return m == CaptureMode::Region || m == CaptureMode::Desktop; }

enum class PieceKind { Bar, SizeTag, TitleTag, Record };

struct Piece {
  PieceKind kind;
  HWND hwnd = nullptr;
  Gfx gfx;
  RectI rect{0, 0, 0, 0};  // screen px
  float scale = 1.0f;
  std::wstring text;
  bool shown = false;
};

struct Picker {
  int symbol = 0;     // core/symbols.h: what dims the screen
  std::wstring fail;  // the step that stopped the picker from opening, with Windows' error, for javil.log
  Palette pal{};
  CaptureMode mode = CaptureMode::Region;
  std::vector<MonitorInfo> mons;
  std::vector<float> scales;  // per monitor
  RectI desk{0, 0, 0, 0};

  HWND input = nullptr;
  std::vector<HWND> dims;
  std::vector<std::optional<RectI>> dim_holes;  // hole currently cut, monitor-local
  std::vector<bool> dim_shown;
  HWND edges[4] = {};                       // border: top, bottom, left, right
  std::optional<RectI> edge_rects[4];       // where each edge is shown, empty while hidden
  HWND grips = nullptr;                     // the 8 grips, one region-shaped window
  std::optional<std::pair<RectI, int>> grips_for;  // selection and grip size the grips window shows
  Piece bar{PieceKind::Bar}, size_tag{PieceKind::SizeTag}, title_tag{PieceKind::TitleTag}, record{PieceKind::Record};
  HBRUSH base_brush = nullptr, highlight_brush = nullptr;

  RegionSelect sel{CaptureMode::Region, {}};
  std::vector<WindowInfo> windows;  // Window mode: z-order snapshot taken on entering the mode
  std::optional<size_t> hover_window, hover_monitor;
  size_t bar_monitor = 0;
  int bar_hover = -1;  // index into mode_bar_parts()
  bool record_hover = false;
  bool record_pressed = false;  // [ RECORD ] pressed, waiting for the release
  bool pressed = false;  // Window / Screen: a press waiting for its release
  PointI last{0, 0};
  bool zorder_locked = false;
  LONGLONG last_apply = 0;     // QueryPerformanceCounter ticks
  bool apply_pending = false;  // kApplyTimer is set

  bool done = false;
  std::optional<CaptureTarget> result;
};

Picker* g_picker = nullptr;

size_t monitor_for(const Picker& pk, PointI p) {
  if (auto i = monitor_at(p, pk.mons)) return *i;
  size_t best = 0;
  long long best_d = -1;
  for (size_t i = 0; i < pk.mons.size(); ++i) {
    const RectI& b = pk.mons[i].bounds;
    const long long dx = std::max({b.l - p.x, 0, p.x - (b.r - 1)}), dy = std::max({b.t - p.y, 0, p.y - (b.b - 1)});
    if (best_d < 0 || dx * dx + dy * dy < best_d) {
      best = i;
      best_d = dx * dx + dy * dy;
    }
  }
  return best;
}

// ---- windows -------------------------------------------------------------------------------------------------------

// nullptr if the window cannot be created or cannot be kept out of screen capture (it is never shown then).
DWORD g_window_error = 0;      // why make_window last returned null
bool g_affinity_failed = false;  // ... and whether it was the exclude-from-capture call

HWND make_window(const wchar_t* cls, DWORD ex, RectI r) {
  HWND h = CreateWindowExW(ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, L"javil", WS_POPUP, r.l, r.t, r.w(), r.h(),
                           nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  g_affinity_failed = false;
  if (!h) {
    g_window_error = GetLastError();
    return nullptr;
  }
  if (!g_allow_capture && !SetWindowDisplayAffinity(h, WDA_EXCLUDEFROMCAPTURE)) {
    g_window_error = GetLastError();
    g_affinity_failed = true;
    DestroyWindow(h);
    return nullptr;
  }
  return h;
}

// "dim window: hiding it from capture failed, error 5" for javil.log.
std::wstring window_failure(const wchar_t* what) {
  return std::wstring(what) + (g_affinity_failed ? L": hiding it from capture failed" : L": could not be created") +
         L", error " + std::to_wstring(g_window_error);
}

// The 50% dot checker for one monitor, pushed once.
bool push_dots(HWND hwnd, const RectI& bounds, Rgb base, int dot) {
  const int w = bounds.w(), h = bounds.h();
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  bool ok = false;
  if (bmp && bits) {
    // Premultiplied BGRA: a dot is opaque `base`; the rest is alpha 1 (still hit-testable, invisible).
    const uint32_t on = 0xFF000000u | (uint32_t(base.r) << 16) | (uint32_t(base.g) << 8) | base.b;
    const uint32_t off = 0x01000000u;
    std::vector<uint32_t> rows[2] = {std::vector<uint32_t>(size_t(w)), std::vector<uint32_t>(size_t(w))};
    for (int x = 0; x < w; ++x) {
      rows[0][size_t(x)] = dim_dot(x, 0, dot) ? on : off;
      rows[1][size_t(x)] = dim_dot(x, dot, dot) ? on : off;
    }
    auto* px = static_cast<uint32_t*>(bits);
    for (int y = 0; y < h; ++y)
      std::memcpy(px + size_t(y) * size_t(w), rows[(y / dot) & 1].data(), size_t(w) * sizeof(uint32_t));
    HGDIOBJ old = SelectObject(mem, bmp);
    POINT dst{bounds.l, bounds.t}, src{0, 0};
    SIZE size{w, h};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    ok = UpdateLayeredWindow(hwnd, screen, &dst, &size, mem, &src, 0, &blend, ULW_ALPHA) != FALSE;
    SelectObject(mem, old);
  }
  if (bmp) DeleteObject(bmp);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  return ok;
}

void show_piece(Piece& p, RectI r, float scale, std::wstring text) {
  if (p.shown && r == p.rect && scale == p.scale && text == p.text) return;
  if (!p.shown || r != p.rect)
    SetWindowPos(p.hwnd, nullptr, r.l, r.t, r.w(), r.h(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  if (r.w() != p.rect.w() || r.h() != p.rect.h()) p.gfx.resize(UINT(r.w()), UINT(r.h()));
  p.rect = r;
  p.scale = scale;
  p.gfx.set_scale(scale);
  p.text = std::move(text);
  p.shown = true;
  InvalidateRect(p.hwnd, nullptr, FALSE);
}

void hide_piece(Piece& p) {
  if (!p.shown) return;
  ShowWindow(p.hwnd, SW_HIDE);
  p.shown = false;
}

// ---- layout --------------------------------------------------------------------------------------------------------

TextStyle bar_style(float s) { return {14.0f * s, true, TextStyle::Left}; }
TextStyle tag_style(float s) { return {12.0f * s, false, TextStyle::Left}; }

// A mode bar part's rectangle, local to the bar.
RectI bar_part_rect(Picker& pk, const ModeBarPart& part) {
  const float s = pk.bar.scale;
  const std::wstring& text = pk.bar.text;
  const int x = S(12, s) + pk.bar.gfx.measure(text.substr(0, part.begin), bar_style(s)).w;
  const int w = pk.bar.gfx.measure(text.substr(part.begin, part.end - part.begin), bar_style(s)).w;
  return {x - S(4, s), 0, x + w + S(4, s), pk.bar.rect.h()};
}

int bar_part_at(Picker& pk, PointI p) {
  if (!pk.bar.shown || !contains(pk.bar.rect, p)) return -1;
  const PointI local{p.x - pk.bar.rect.l, p.y - pk.bar.rect.t};
  const auto parts = mode_bar_parts();
  for (size_t i = 0; i < parts.size(); ++i)
    if (contains(bar_part_rect(pk, parts[i]), local)) return int(i);
  return -1;
}

bool on_record(const Picker& pk, PointI p) { return pk.record.shown && contains(pk.record.rect, p); }

int grip_hit_size(const Picker& pk) {
  const auto& r = pk.sel.rect();
  return S(12, pk.scales[monitor_for(pk, r ? centre(*r) : pk.last)]);  // 8 px grips plus a little slack
}

void layout_bar(Picker& pk) {
  const RectI m = pk.mons[pk.bar_monitor].bounds;
  const float s = pk.scales[pk.bar_monitor];
  std::wstring text = mode_bar_text(pk.mode);
  const int w = pk.bar.gfx.measure(text, bar_style(s)).w + 2 * S(12, s), h = S(28, s);
  const int x = m.l + (m.w() - w) / 2, y = m.t + S(12, s);
  show_piece(pk.bar, {x, y, x + w, y + h}, s, std::move(text));
}

void layout_tags(Picker& pk) {
  const auto& sel = pk.sel.rect();
  if (is_region_mode(pk.mode) && sel && !is_empty(*sel) && pk.sel.active()) {  // dragging: the tag follows the corner
    const RectI r = *sel;
    const size_t mi = monitor_for(pk, pk.last);
    const float s = pk.scales[mi];
    std::wstring text = size_tag_text(r);
    const Size tag{pk.size_tag.gfx.measure(text, tag_style(s)).w + 2 * S(8, s), S(20, s)};
    const PointI at = drag_tag_position(r, pk.last, tag, pk.mons[mi].bounds, S(12, s));
    show_piece(pk.size_tag, {at.x, at.y, at.x + tag.w, at.y + tag.h}, s, std::move(text));
    hide_piece(pk.record);
    pk.record_hover = pk.record_pressed = false;
  } else if (is_region_mode(pk.mode) && sel && !is_empty(*sel)) {
    const RectI r = *sel;
    const size_t mi = monitor_for(pk, {r.r - 1, r.b - 1});
    const float s = pk.scales[mi];
    std::wstring text = size_tag_text(r);
    const Size tag{pk.size_tag.gfx.measure(text, tag_style(s)).w + 2 * S(8, s), S(20, s)};
    const bool rec = pk.sel.confirmable();
    const Size btn = rec ? Size{pk.record.gfx.measure(L"[ RECORD ]", bar_style(s)).w + 2 * S(12, s), S(28, s)}
                         : Size{0, 0};
    const int gap = S(12, s);
    const Size row{tag.w + (rec ? gap + btn.w : 0), std::max(tag.h, btn.h)};
    const PointI at = tag_row_position(r, row, pk.mons[mi].bounds, gap);
    const int tx = at.x + row.w - tag.w, ty = at.y + (row.h - tag.h) / 2;
    show_piece(pk.size_tag, {tx, ty, tx + tag.w, ty + tag.h}, s, std::move(text));
    if (rec) {
      const int by = at.y + (row.h - btn.h) / 2;
      show_piece(pk.record, {at.x, by, at.x + btn.w, by + btn.h}, s, L"RECORD");
    } else {
      hide_piece(pk.record);
      pk.record_hover = pk.record_pressed = false;
    }
  } else {
    hide_piece(pk.size_tag);
    hide_piece(pk.record);
    pk.record_hover = pk.record_pressed = false;
  }

  if (pk.mode == CaptureMode::Window && pk.hover_window) {
    const WindowInfo& w = pk.windows[*pk.hover_window];
    const size_t mi = monitor_for(pk, {w.bounds.l, w.bounds.t});
    const RectI m = pk.mons[mi].bounds;
    const float s = pk.scales[mi];
    const int pad = S(8, s), bw = S(2, s);
    const int char_w = std::max(1, pk.title_tag.gfx.measure(L"0000000000", tag_style(s)).w / 10);
    const int room = std::min(w.bounds.w(), m.w()) - 2 * bw - 2 * pad;
    std::wstring text = trim_to_chars(w.title.empty() ? L"UNTITLED WINDOW" : w.title, size_t(std::max(room, 0) / char_w));
    if (text.empty()) {
      hide_piece(pk.title_tag);
      return;
    }
    const int tw = pk.title_tag.gfx.measure(text, tag_style(s)).w + 2 * pad, th = S(20, s);
    const int x = std::max(w.bounds.l + bw, m.l), y = std::max(w.bounds.t + bw, m.t);
    show_piece(pk.title_tag, {x, y, x + tw, y + th}, s, std::move(text));
  } else {
    hide_piece(pk.title_tag);
  }
}

// The border (outside a region, inside a window or screen) and, for a settled region, the grips.
void layout_frame(Picker& pk, std::optional<RectI> r, bool outside, bool grips) {
  std::optional<RectI> edges[4];
  std::optional<std::pair<RectI, int>> grips_for;
  if (r && !is_empty(*r)) {
    const float s = pk.scales[monitor_for(pk, centre(*r))];
    const int bw = S(2, s);
    const RectI o = outside ? RectI{r->l - bw, r->t - bw, r->r + bw, r->b + bw} : *r;
    edges[0] = RectI{o.l, o.t, o.r, o.t + bw};
    edges[1] = RectI{o.l, o.b - bw, o.r, o.b};
    edges[2] = RectI{o.l, o.t + bw, o.l + bw, o.b - bw};
    edges[3] = RectI{o.r - bw, o.t + bw, o.r, o.b - bw};
    if (grips) grips_for = std::pair{*r, S(8, s)};
  }
  // One deferred batch: every separate top-level move makes the system recompute what is visible.
  HDWP batch = BeginDeferWindowPos(4);
  for (int i = 0; i < 4; ++i) {
    if (edges[i] == pk.edge_rects[i]) continue;
    const RectI e = edges[i].value_or(RectI{0, 0, 0, 0});
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (edges[i] ? SWP_SHOWWINDOW : SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE);
    if (batch) batch = DeferWindowPos(batch, pk.edges[i], nullptr, e.l, e.t, e.w(), e.h(), flags);
    pk.edge_rects[i] = edges[i];
  }
  if (batch) EndDeferWindowPos(batch);

  if (grips_for == pk.grips_for) return;
  pk.grips_for = grips_for;
  if (!grips_for) {
    ShowWindow(pk.grips, SW_HIDE);
    return;
  }
  const auto& [sel, gs] = *grips_for;
  RectI box = grip_rect(sel, Grip::TopLeft, gs);
  for (Grip g : kGrips) box = unite(box, grip_rect(sel, g, gs));
  HRGN rgn = CreateRectRgn(0, 0, 0, 0);
  for (Grip g : kGrips) {
    const RectI q = offset(grip_rect(sel, g, gs), -box.l, -box.t);
    HRGN sq = CreateRectRgn(q.l, q.t, q.r, q.b);
    CombineRgn(rgn, rgn, sq, RGN_OR);
    DeleteObject(sq);
  }
  SetWindowRgn(pk.grips, rgn, FALSE);  // the system owns rgn now
  SetWindowPos(pk.grips, nullptr, box.l, box.t, box.w(), box.h(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(pk.grips, nullptr, FALSE);
}

// Drag updates are capped at about 60 a second: each one moves several windows and re-cuts the hole.
constexpr UINT_PTR kApplyTimer = 1;
constexpr LONGLONG kApplyIntervalUs = 16000;

LONGLONG now_us() {
  LARGE_INTEGER f, c;
  QueryPerformanceFrequency(&f);
  QueryPerformanceCounter(&c);
  return c.QuadPart * 1000000 / f.QuadPart;
}

void apply_now(Picker& pk);

// Brings every window in line with the state now.
void apply(Picker& pk) {
  if (pk.apply_pending) {
    KillTimer(pk.input, kApplyTimer);
    pk.apply_pending = false;
  }
  pk.last_apply = now_us();
  apply_now(pk);
}

// apply(), or a one-shot timer for the rest of the interval when the last update was too recent.
void apply_soon(Picker& pk) {
  if (pk.apply_pending) return;
  const LONGLONG since = now_us() - pk.last_apply;
  if (since >= kApplyIntervalUs) {
    apply(pk);
    return;
  }
  SetTimer(pk.input, kApplyTimer, UINT((kApplyIntervalUs - since + 999) / 1000), nullptr);
  pk.apply_pending = true;
}

// The hole, hidden dots, frame, tags, bar.
void apply_now(Picker& pk) {
  std::optional<RectI> hole, framed;
  bool outside = false, grips = false;
  switch (pk.mode) {
    case CaptureMode::Region:
    case CaptureMode::Desktop:
      if (pk.sel.rect() && !is_empty(*pk.sel.rect())) {
        hole = framed = *pk.sel.rect();
        outside = true;
        grips = !pk.sel.active();
      }
      break;
    case CaptureMode::Window:
      if (pk.hover_window) hole = framed = pk.windows[*pk.hover_window].bounds;
      break;
    case CaptureMode::Screen:
      if (pk.hover_monitor) framed = pk.mons[*pk.hover_monitor].bounds;
      break;
  }

  for (size_t i = 0; i < pk.dims.size(); ++i) {
    const RectI& b = pk.mons[i].bounds;
    const bool show = !(pk.mode == CaptureMode::Screen && pk.hover_monitor == i);
    if (show != pk.dim_shown[i]) {
      ShowWindow(pk.dims[i], show ? SW_SHOWNA : SW_HIDE);
      pk.dim_shown[i] = show;
    }
    std::optional<RectI> local;
    if (hole) {
      const RectI x = intersect(*hole, b);
      if (!is_empty(x)) local = offset(x, -b.l, -b.t);
    }
    if (local == pk.dim_holes[i]) continue;
    pk.dim_holes[i] = local;
    if (!local) {
      SetWindowRgn(pk.dims[i], nullptr, TRUE);
    } else {
      HRGN rgn = CreateRectRgn(0, 0, b.w(), b.h());
      HRGN cut = CreateRectRgn(local->l, local->t, local->r, local->b);
      CombineRgn(rgn, rgn, cut, RGN_DIFF);
      DeleteObject(cut);
      SetWindowRgn(pk.dims[i], rgn, TRUE);
    }
  }

  layout_frame(pk, framed, outside, grips);
  layout_tags(pk);
  layout_bar(pk);
}

// ---- actions -------------------------------------------------------------------------------------------------------

void finish(Picker& pk, std::optional<CaptureTarget> t) {
  if (pk.done) return;
  pk.result = std::move(t);
  pk.done = true;
  // A sent message (WM_DISPLAYCHANGE is broadcast) runs inside GetMessage, which would keep waiting: wake the loop.
  PostMessageW(pk.input, WM_NULL, 0, 0);
}

uint32_t pid_at(const Picker& pk, PointI p) {
  const auto ws = enumerate_windows(pk.input);
  const auto i = pick_window(p, ws);
  return i ? ws[*i].pid : 0;
}

void confirm_region(Picker& pk) {
  if (!is_region_mode(pk.mode) || !pk.sel.confirmable()) return;
  const RectI r = even_rect(*pk.sel.rect());
  finish(pk, CaptureTarget{pk.mode, r, 0, pid_at(pk, centre(r)), monitors_touching(r, pk.mons)});
}

// Picks from the snapshot the press refreshed, so the click takes the window that was framed.
void confirm_window(Picker& pk, PointI p) {
  const auto i = pick_window(p, pk.windows);
  if (!i) return;
  const WindowInfo& w = pk.windows[*i];
  finish(pk, CaptureTarget{CaptureMode::Window, w.bounds, w.hwnd, w.pid, monitors_touching(w.bounds, pk.mons)});
}

void confirm_screen(Picker& pk, PointI p) {
  const auto i = monitor_at(p, pk.mons);
  if (!i) return;
  const RectI r = pk.mons[*i].bounds;
  finish(pk, CaptureTarget{CaptureMode::Screen, r, 0, pid_at(pk, centre(r)), {*i}});
}

void enter_mode(Picker& pk, CaptureMode m) {
  if (GetCapture() == pk.input) ReleaseCapture();
  pk.mode = m;
  pk.sel = RegionSelect(m, pk.mons);
  pk.pressed = false;
  pk.windows.clear();
  pk.hover_window.reset();
  pk.hover_monitor.reset();
  if (m == CaptureMode::Window) {
    pk.windows = enumerate_windows(pk.input);
    pk.hover_window = pick_window(pk.last, pk.windows);
  } else if (m == CaptureMode::Screen) {
    pk.hover_monitor = monitor_at(pk.last, pk.mons);
  }
  apply(pk);
}

void on_down(Picker& pk, PointI p) {
  pk.last = p;
  const int part = bar_part_at(pk, p);
  if (part >= 0) {
    const auto mode = mode_bar_parts()[size_t(part)].mode;
    if (mode)
      enter_mode(pk, *mode);
    else
      finish(pk, std::nullopt);  // [ ESC ]
    return;
  }
  SetCapture(pk.input);
  if (on_record(pk, p)) {  // fires on the release, inside the button
    pk.record_pressed = true;
    InvalidateRect(pk.record.hwnd, nullptr, FALSE);
    return;
  }
  if (is_region_mode(pk.mode)) {
    pk.sel.press(p, grip_hit_size(pk));
    apply(pk);
  } else {
    pk.pressed = true;
    if (pk.mode == CaptureMode::Window) {  // the window framed now is the one the release picks
      pk.windows = enumerate_windows(pk.input);
      pk.hover_window = pick_window(p, pk.windows);
      apply(pk);
    }
  }
}

void on_move(Picker& pk, PointI p) {
  pk.last = p;
  if (pk.sel.active()) {
    pk.sel.move(p);
    apply_soon(pk);
    return;
  }
  bool changed = false;
  if (!pk.pressed) {
    const size_t m = monitor_for(pk, p);
    if (m != pk.bar_monitor) {
      pk.bar_monitor = m;
      changed = true;
    }
  }
  if (pk.mode == CaptureMode::Window) {
    const auto w = pick_window(p, pk.windows);
    if (w != pk.hover_window) {
      pk.hover_window = w;
      changed = true;
    }
  } else if (pk.mode == CaptureMode::Screen) {
    const auto m = monitor_at(p, pk.mons);
    if (m != pk.hover_monitor) {
      pk.hover_monitor = m;
      changed = true;
    }
  }
  if (changed) apply(pk);
  const int bh = bar_part_at(pk, p);
  if (bh != pk.bar_hover) {
    pk.bar_hover = bh;
    InvalidateRect(pk.bar.hwnd, nullptr, FALSE);
  }
  const bool rh = on_record(pk, p);
  if (rh != pk.record_hover) {
    pk.record_hover = rh;
    InvalidateRect(pk.record.hwnd, nullptr, FALSE);
  }
}

void on_up(Picker& pk, PointI p) {
  pk.last = p;
  if (pk.record_pressed) {
    pk.record_pressed = false;
    InvalidateRect(pk.record.hwnd, nullptr, FALSE);
    if (on_record(pk, p)) confirm_region(pk);
  } else if (pk.sel.active()) {
    pk.sel.release(p);
    apply(pk);
  } else if (pk.pressed) {
    pk.pressed = false;
    if (pk.mode == CaptureMode::Window) confirm_window(pk, p);
    if (pk.mode == CaptureMode::Screen) confirm_screen(pk, p);
  }
  if (GetCapture() == pk.input) ReleaseCapture();
}

void on_key(Picker& pk, WPARAM vk) {
  if (vk == VK_ESCAPE) {
    finish(pk, std::nullopt);
  } else if (vk == VK_RETURN) {
    confirm_region(pk);
  } else if (const auto m = mode_for_key(unsigned(vk)); m && *m != pk.mode) {
    enter_mode(pk, *m);
  }
}

HCURSOR cursor_for(Picker& pk) {
  POINT c{};
  GetCursorPos(&c);
  const PointI p{c.x, c.y};
  if (bar_part_at(pk, p) >= 0 || on_record(pk, p) || !is_region_mode(pk.mode))
    return LoadCursorW(nullptr, IDC_ARROW);
  return load_pick_cursor(pk.sel.cursor_at(p, grip_hit_size(pk)));
}

// ---- painting ------------------------------------------------------------------------------------------------------

void paint_piece(Picker& pk, Piece& p) {
  Gfx& g = p.gfx;
  const float s = p.scale;
  const RectI r{0, 0, p.rect.w(), p.rect.h()};
  g.begin();
  switch (p.kind) {
    case PieceKind::Bar: {  // a QRush title bar: dither fill, base bold text; the hovered part inverts
      g.fill(r, pk.pal.dither);
      g.text(p.text, {S(12, s), 0, r.r, r.b}, pk.pal.base, bar_style(s));
      if (pk.bar_hover >= 0) {
        const ModeBarPart part = mode_bar_parts()[size_t(pk.bar_hover)];
        const RectI pr = bar_part_rect(pk, part);
        g.fill(pr, pk.pal.highlight);
        g.text(std::wstring_view(p.text).substr(part.begin, part.end - part.begin), {pr.l + S(4, s), 0, pr.r, r.b},
               pk.pal.base, bar_style(s));
      }
      break;
    }
    case PieceKind::SizeTag:
    case PieceKind::TitleTag:
      g.fill(r, pk.pal.dither);
      g.text(p.text, {S(8, s), 0, r.r, r.b}, pk.pal.base, tag_style(s));
      break;
    case PieceKind::Record: {
      Button b;
      b.rect = r;
      b.label = p.text;
      b.primary = true;
      b.hover = pk.record_hover;
      b.pressed = pk.record_pressed;
      b.paint(g, pk.pal, s);
      break;
    }
  }
  g.end();
}

Piece* piece_of(Picker& pk, HWND h) {
  for (Piece* p : {&pk.bar, &pk.size_tag, &pk.title_tag, &pk.record})
    if (p->hwnd == h) return p;
  return nullptr;
}

PointI screen_point(HWND h, LPARAM lp) {
  POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  ClientToScreen(h, &pt);
  return {pt.x, pt.y};
}

LRESULT CALLBACK overlay_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  Picker* pk = g_picker;
  if (!pk) return DefWindowProcW(h, msg, wp, lp);
  const bool is_input = h == pk->input;
  switch (msg) {
    case WM_NCHITTEST:
      if (!is_input) return HTTRANSPARENT;
      break;
    case WM_MOUSEACTIVATE:
      if (!is_input) return MA_NOACTIVATE;
      break;
    case WM_WINDOWPOSCHANGING:
      if (is_input && pk->zorder_locked) reinterpret_cast<WINDOWPOS*>(lp)->flags |= SWP_NOZORDER;
      break;
    case WM_DPICHANGED:
      return 0;  // physical px throughout; windows keep the size and place they were given
    case WM_DISPLAYCHANGE:
    case WM_CLOSE:
      finish(*pk, std::nullopt);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      if (Piece* p = piece_of(*pk, h)) {
        paint_piece(*pk, *p);
      } else {  // input is base; the border edges and grips are highlight
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, is_input ? pk->base_brush : pk->highlight_brush);
      }
      EndPaint(h, &ps);
      return 0;
    }
    case WM_SETCURSOR:
      if (is_input && LOWORD(lp) == HTCLIENT) {
        SetCursor(cursor_for(*pk));
        return TRUE;
      }
      break;
    case WM_LBUTTONDOWN:
      if (is_input) on_down(*pk, screen_point(h, lp));
      return 0;
    case WM_MOUSEMOVE:
      if (is_input) on_move(*pk, screen_point(h, lp));
      return 0;
    case WM_LBUTTONUP:
      if (is_input) on_up(*pk, screen_point(h, lp));
      return 0;
    case WM_CAPTURECHANGED:  // capture taken away mid-drag: settle where the pointer was last seen
      if (is_input && pk->sel.active()) {
        pk->sel.release(pk->last);
        apply(*pk);
      }
      if (is_input) pk->pressed = pk->record_pressed = false;
      return 0;
    case WM_TIMER:
      if (is_input && wp == kApplyTimer) apply(*pk);
      return 0;
    case WM_KEYDOWN:
      if (is_input) on_key(*pk, wp);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

bool register_classes() {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = overlay_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  for (const wchar_t* cls : kClasses) {
    wc.lpszClassName = cls;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  }
  return true;
}

bool open_windows(Picker& pk, CaptureMode initial) {
  // Input, then the dots: plain GDI, shown before anything loads Direct2D or DirectWrite.
  pk.input = make_window(kInputClass, WS_EX_LAYERED, pk.desk);
  if (!pk.input) {
    pk.fail = window_failure(L"input window");
    return false;
  }
  if (!SetLayeredWindowAttributes(pk.input, 0, 1, LWA_ALPHA)) {
    pk.fail = L"input window: transparency failed, error " + std::to_wstring(GetLastError());
    return false;
  }
  for (const MonitorInfo& m : pk.mons) {
    HWND dim = make_window(kDimClass, WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, m.bounds);
    if (!dim) {
      pk.fail = window_failure(L"dim window");
      return false;
    }
    pk.dims.push_back(dim);
    const float scale = float(GetDpiForWindow(dim)) / 96.0f;
    pk.scales.push_back(scale);
    if (!push_dots(dim, m.bounds, pk.pal.base, dot_size_px(scale))) {
      pk.fail = L"dim window: drawing the dots failed, error " + std::to_wstring(GetLastError());
      return false;
    }
  }
  pk.dim_holes.assign(pk.dims.size(), std::nullopt);
  pk.dim_shown.assign(pk.dims.size(), true);

  ShowWindow(pk.input, SW_SHOW);  // lowest; it takes the keyboard
  for (HWND dim : pk.dims)
    SetWindowPos(dim, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  pk.zorder_locked = true;
  SetForegroundWindow(pk.input);

  // Frame and Gfx pieces, hidden until needed, stacked above the dots.
  for (HWND* h : {&pk.edges[0], &pk.edges[1], &pk.edges[2], &pk.edges[3], &pk.grips}) {
    *h = make_window(kFrameClass, WS_EX_NOACTIVATE, {0, 0, 1, 1});
    if (!*h) {
      pk.fail = window_failure(L"frame window");
      return false;
    }
    SetWindowPos(*h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  for (Piece* p : {&pk.bar, &pk.size_tag, &pk.title_tag, &pk.record}) {
    p->hwnd = make_window(kPieceClass, WS_EX_NOACTIVATE, {0, 0, 1, 1});
    if (!p->hwnd) {
      pk.fail = window_failure(L"toolbar window");
      return false;
    }
    if (!p->gfx.init_hwnd(p->hwnd)) {
      pk.fail = L"toolbar window: Direct2D could not draw in it";
      return false;
    }
    p->rect = {0, 0, 1, 1};
    SetWindowPos(p->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }

  POINT c{};
  GetCursorPos(&c);
  pk.last = {c.x, c.y};
  pk.bar_monitor = monitor_for(pk, pk.last);
  enter_mode(pk, initial);
  return true;
}

void close_windows(Picker& pk) {
  if (GetCapture()) ReleaseCapture();
  for (Piece* p : {&pk.bar, &pk.size_tag, &pk.title_tag, &pk.record})
    if (p->hwnd) DestroyWindow(p->hwnd);
  for (HWND h : {pk.edges[0], pk.edges[1], pk.edges[2], pk.edges[3], pk.grips})
    if (h) DestroyWindow(h);
  for (HWND dim : pk.dims) DestroyWindow(dim);
  if (pk.input) DestroyWindow(pk.input);
}

}  // namespace

void picker_debug_allow_capture(bool on) { g_allow_capture = on; }

void cancel_picker() {
  if (g_picker) finish(*g_picker, std::nullopt);
}

std::optional<CaptureTarget> run_picker(CaptureMode initial, const Settings& settings, int symbol, bool& failed) {
  failed = false;
  Picker pk;
  pk.symbol = symbol;
  pk.pal = palette_for(settings.theme);
  pk.mons = enumerate_monitors(false);  // HDR is not needed to pick, and dxgi would delay the overlay
  if (pk.mons.empty() || !register_classes()) {
    log_failure(pk.mons.empty() ? L"picker: no monitors found"
                                : L"picker: window classes failed, error " + std::to_wstring(GetLastError()));
    failed = true;
    return std::nullopt;
  }
  pk.desk = desktop_bounds(pk.mons);
  pk.sel = RegionSelect(initial, pk.mons);
  pk.base_brush = CreateSolidBrush(RGB(pk.pal.base.r, pk.pal.base.g, pk.pal.base.b));
  pk.highlight_brush = CreateSolidBrush(RGB(pk.pal.highlight.r, pk.pal.highlight.g, pk.pal.highlight.b));

  g_picker = &pk;
  if (open_windows(pk, initial)) {
    MSG msg;
    while (!pk.done) {
      const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
      if (got == 0) {
        PostQuitMessage(int(msg.wParam));  // leave WM_QUIT for the caller's loop
        break;
      }
      if (got < 0) break;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  } else {
    failed = true;
    std::wstring screens;
    for (const MonitorInfo& m : pk.mons)
      screens += L" " + std::to_wstring(m.bounds.w()) + L"x" + std::to_wstring(m.bounds.h()) + L"@" +
                 std::to_wstring(m.bounds.l) + L"," + std::to_wstring(m.bounds.t);
    log_failure(L"picker: could not open (" + (pk.fail.empty() ? std::wstring(L"unknown step") : pk.fail) +
                L"); screens:" + screens);
  }
  pk.done = true;
  close_windows(pk);
  g_picker = nullptr;
  DeleteObject(pk.base_brush);
  DeleteObject(pk.highlight_brush);
  return pk.result;
}

}  // namespace javil
