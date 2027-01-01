#include "shot/shot_window.h"

#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <optional>
#include <thread>

#include "core/annotator.h"
#include "core/format.h"
#include "core/gif_logic.h"
#include "core/intro_logic.h"
#include "core/picker_logic.h"
#include "core/ipc.h"
#include "core/selection.h"
#include "recorder/recorder_main.h"
#include "core/settings.h"
#include "core/shot_model.h"
#include "core/symbols.h"
#include "shot/gif_capture.h"
#include "shot/gif_clip.h"
#include "shot/gif_encode.h"
#include "shot/shot_capture.h"
#include "shot/shot_output.h"
#include "shot/shot_render.h"
#include "shot/shot_ui.h"
#include "ui/gfx.h"
#include "ui/sound_player.h"
#include "ui/widgets.h"

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

// A video recording is running (its process holds kRecorderMutexName): the screenshot and GIF sounds would be captured
// with system sound, so they are skipped.
bool recording_running() {
  const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kRecorderMutexName);
  if (!m) return false;
  CloseHandle(m);
  return true;
}

void play_shot_sound(Sound sound, int volume) {
  if (volume > 0 && !recording_running()) play_sound_async(sound, volume);
}

constexpr UINT_PTR kAnimTimer = 1;   // ~60 fps while a menu unrolls
constexpr UINT_PTR kCaretTimer = 2;  // 500 ms caret blink while typing
constexpr UINT_PTR kToastTimer = 3;  // hides a "SAVED" style note
constexpr UINT_PTR kPlayTimer = 4;   // the GIF editor's playback, kGifCaptureFps
constexpr int kMenuUnrollMs = 220;

constexpr UINT kMsgGifDone = WM_APP + 20;      // the recording ended: wParam is a GifRecorder::End
constexpr UINT kMsgGifProgress = WM_APP + 21;  // export worker: wParam frames written, lParam of how many
constexpr UINT kMsgGifExported = WM_APP + 22;  // export worker finished: wParam 1 if the file was written

struct Shot {
  int symbol = 0;  // core/symbols.h: what dims the screen outside the area
  DimTile dim;     // and its picture, for dim_scale
  float dim_scale = 0;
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
  bool keep_copied = false;  // COPY also leaves a file in Screenshots
  ShotUi ui;
  Annotator ann{set, [](TextItem& t) { measure_text(t); }};  // the tools' input, shared with live drawing

  enum class Phase { Selecting, Recording, Editing } phase = Phase::Selecting;
  RectI sel{};
  // The area being picked, and the screenshot editor's area while it is adjusted: the pickers' shared selection, in
  // desktop pixels. A GIF's area settles with grips and waits for Enter or [ RECORD ]; a screenshot's opens the
  // editor at once and is adjusted there.
  RegionSelect area{CaptureMode::Desktop, {}, 4};
  bool pressed = false;  // a press in the picker that is not a drag yet: a click picks the window under it
  bool off_area = false;  // that press was off a settled area: as a click or a drag too small, it lets the area go
  bool record_pressed = false, record_hover = false;  // the GIF picker's [ RECORD ]
  POINT down{}, cursor{};
  RectI hover_win{};

  bool caret_on = true;
  bool slider_drag = false;
  int slider_row = 0;

  std::wstring toast;
  ULONGLONG menu_start = 0;

  // GIF mode (--gif): the selection is recorded, then edited here as it plays.
  bool gif = false;
  ThemeId theme = ThemeId{};
  int volume_screenshot = 0, volume_gif = 0;  // [sounds] volumes, read when the editor opens (0: off; tests stay silent)
  bool drawing = false;  // drawing while recording ([recording] drawing, read when the editor opens)
  GifClip clip;
  std::unique_ptr<GifRecorder> recorder;
  GifBarState gb;
  GifHit gif_hover = GifHit::None, gif_drag = GifHit::None;
  ComPtr<ID2D1Bitmap> frame_bmp;  // the frame on show
  ID2D1RenderTarget* frame_owner = nullptr;
  int frame_shown = -1;
  std::vector<uint32_t> frame_px;
  // An export (save, copy, share) runs on its own thread; the window hears back by message.
  std::thread job;
  std::atomic<bool> job_cancel{false};
  Btn job_btn = Btn::Count;
  std::wstring job_path;
  ShotImage job_still;

  ~Shot() {
    job_cancel = true;
    if (job.joinable()) job.join();
    recorder.reset();
  }
};

Shot* g_shot = nullptr;

bool inside(RectI r, int x, int y) { return x >= r.l && x < r.r && y >= r.t && y < r.b; }
float dpi_scale(const Shot& s, int x, int y) {
  return float(s.grab.monitor_dpi[size_t(monitor_at(s.grab, x, y))]) / 96.0f;
}

// The grabbed monitors as the shared selection takes them (desktop pixels).
std::vector<MonitorInfo> grab_monitors(const ScreenGrab& g) {
  std::vector<MonitorInfo> m;
  for (size_t i = 0; i < g.monitors.size(); ++i) m.push_back({g.monitors[i], uint64_t(i), 60, false});
  return m;
}

// The grips' drawn size and the slightly larger size a press finds them by, at the DPI under the area's centre.
float area_scale(const Shot& s) {
  const auto& r = s.area.rect();
  return r ? dpi_scale(s, (r->l + r->r) / 2, (r->t + r->b) / 2) : dpi_scale(s, s.cursor.x, s.cursor.y);
}
int grip_draw_size(const Shot& s) { return std::max(6, int(std::lround(8 * area_scale(s)))); }
int grip_hit_size(const Shot& s) { return std::max(8, int(std::lround(12 * area_scale(s)))); }

// The GIF picker's area has settled: it waits for Enter or [ RECORD ], and can still be adjusted.
bool gif_area_settled(const Shot& s) {
  return s.gif && s.phase == Shot::Phase::Selecting && s.area.confirmable();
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

// The GIF frame on show as a bitmap on the current target, decoded when the playhead moves.
ID2D1Bitmap* frame_bitmap(Shot& s, Gfx& g) {
  const Size fs = s.clip.size();
  if (s.clip.count() == 0 || fs.w <= 0 || fs.h <= 0 || !g.target()) return nullptr;
  if (s.frame_owner != g.target()) {
    s.frame_bmp.Reset();
    s.frame_owner = g.target();
    s.frame_shown = -1;
  }
  if (!s.frame_bmp) {
    const D2D1_BITMAP_PROPERTIES bp =
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(g.target()->CreateBitmap(D2D1::SizeU(UINT(fs.w), UINT(fs.h)), bp, &s.frame_bmp))) return nullptr;
  }
  if (s.frame_shown != s.gb.cur && s.clip.frame(s.gb.cur, s.frame_px)) {
    s.frame_bmp->CopyFromMemory(nullptr, s.frame_px.data(), UINT(fs.w * 4));
    s.frame_shown = s.gb.cur;
  }
  return s.frame_bmp.Get();
}

// Everything but `lit` is dimmed with the run's symbol (the whole screen when lit is empty).
void dim_outside(Gfx& g, Shot& s, RectI lit, float scale) {
  const int w = s.grab.virt.w(), h = s.grab.virt.h();
  if (s.dim.px.empty() || s.dim_scale != scale) {
    s.dim = dim_tile(s.symbol, dim_ink(s.theme), scale);
    s.dim_scale = scale;
  }
  auto dim = [&](RectI r) { g.tile(r, s.dim.w, s.dim.h, s.dim.px); };
  if (lit.w() <= 0 || lit.h() <= 0) {
    dim({0, 0, w, h});
    return;
  }
  dim({0, 0, w, lit.t});
  dim({0, lit.b, w, h});
  dim({0, lit.t, lit.l, lit.b});
  dim({lit.r, lit.t, w, lit.b});
}

Size plate_size(Gfx& g, const std::wstring& text, float scale) {
  const Size t = g.measure(text, TextStyle{11.0f * scale, true, TextStyle::Center});
  return {t.w + int(18 * scale), int(22 * scale)};
}

void plate_in(Gfx& g, const Palette& pal, const std::wstring& text, RectI r, float scale, bool inverted = false) {
  const TextStyle st{11.0f * scale, true, TextStyle::Center};
  g.fill(r, inverted ? pal.highlight : pal.base);
  g.frame(r, pal.highlight, 1);
  g.text(text, r, inverted ? pal.base : pal.highlight, st);
}

void plate(Gfx& g, const Palette& pal, const std::wstring& text, int cx, int top, float scale) {
  const Size sz = plate_size(g, text, scale);
  plate_in(g, pal, text, {cx - sz.w / 2, top, cx - sz.w / 2 + sz.w, top + sz.h}, scale);
}

constexpr wchar_t kRecordText[] = L"[ RECORD ]";

// The GIF picker's [ RECORD ], right-aligned under the settled area (else above it, else inside it); empty while
// there is nothing to record.
RectI record_rect(Shot& s, Gfx& g) {
  if (!gif_area_settled(s)) return {0, 0, 0, 0};
  const RectI a = *s.area.rect();
  const float scale = area_scale(s);
  const Size sz = plate_size(g, kRecordText, scale);
  const RectI mon = s.grab.monitors[size_t(monitor_at(s.grab, (a.l + a.r) / 2, (a.t + a.b) / 2))];
  const PointI p = tag_row_position(a, sz, mon, int(8 * scale));
  return {p.x, p.y, p.x + sz.w, p.y + sz.h};
}

// The eight grips around a settled area: highlight squares edged in base.
void paint_grips(Gfx& g, const Shot& s, RectI r) {
  const int gs = grip_draw_size(s);
  for (Grip k : kGrips) {
    const RectI q = grip_rect(r, k, gs);
    g.fill(q, s.pal.highlight);
    g.frame(q, s.pal.base, 1);
  }
}

// "W × H" over the top-left of the area, while it is dragged or adjusted.
void paint_size_plate(Gfx& g, const Shot& s, RectI r, float scale) {
  plate(g, s.pal, std::to_wstring(r.w()) + L" × " + std::to_wstring(r.h()), r.l + int(50 * scale),
        std::max(0, r.t - int(28 * scale)), scale);
}

void paint_shot(Gfx& g, Shot& s) {
  ID2D1RenderTarget* rt = g.target();
  if (!rt) return;
  const int w = s.grab.virt.w(), h = s.grab.virt.h();
  if (ID2D1Bitmap* b = screen_bitmap(s, g))
    rt->DrawBitmap(b, D2D1::RectF(0, 0, float(w), float(h)), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);

  if (s.phase == Shot::Phase::Selecting) {
    const float scale = dpi_scale(s, s.cursor.x, s.cursor.y);
    const bool picked = s.area.rect().has_value();
    const RectI lit = picked ? *s.area.rect() : s.hover_win;
    dim_outside(g, s, lit, scale);
    if (lit.w() > 0) g.frame(lit, s.pal.highlight, std::max(2, int(2 * scale)));
    if (picked && s.area.active()) paint_size_plate(g, s, lit, scale);
    const bool settled = gif_area_settled(s);
    if (settled) {
      paint_grips(g, s, lit);
      paint_size_plate(g, s, lit, area_scale(s));
      plate_in(g, s.pal, kRecordText, record_rect(s, g), area_scale(s), s.record_hover || s.record_pressed);
    }
    const RectI mon = s.grab.monitors[size_t(monitor_at(s.grab, s.cursor.x, s.cursor.y))];
    plate(g, s.pal,
          settled  ? L"DRAG THE HANDLES TO RESIZE   ·   DRAG INSIDE TO MOVE   ·   ENTER: RECORD   ·   ESC: CANCEL"
          : s.gif  ? L"DRAG AN AREA TO RECORD A GIF   ·   CLICK A WINDOW   ·   SPACE: WHOLE SCREEN   ·   ESC: CANCEL"
                   : L"DRAG AN AREA   ·   CLICK A WINDOW   ·   SPACE: WHOLE SCREEN   ·   ESC: CANCEL",
          (mon.l + mon.r) / 2, mon.t + int(24 * scale), scale);
    if (!s.toast.empty()) plate(g, s.pal, s.toast, (mon.l + mon.r) / 2, mon.t + int(54 * scale), scale);
    return;
  }
  if (s.phase == Shot::Phase::Recording) return;  // the window is hidden

  const float scale = s.ui.scale;
  dim_outside(g, s, s.sel, scale);
  rt->PushAxisAlignedClip(D2D1::RectF(float(s.sel.l), float(s.sel.t), float(s.sel.r), float(s.sel.b)),
                          D2D1_ANTIALIAS_MODE_ALIASED);
  if (s.gif) {
    if (ID2D1Bitmap* f = frame_bitmap(s, g))
      rt->DrawBitmap(f, D2D1::RectF(float(s.sel.l), float(s.sel.t), float(s.sel.r), float(s.sel.b)), 1.0f,
                     D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  }
  const std::optional<ShotItem> live = s.ann.live();
  draw_items(rt, s.ann.doc().items(), live ? &*live : nullptr, 0, 0);
  const TextItem* typed = s.ann.typing() && live ? std::get_if<TextItem>(&*live) : nullptr;
  if (typed && s.caret_on) {
    // The caret after the last character of the last line.
    TextItem whole = *typed;
    measure_text(whole);
    const size_t nl = typed->text.find_last_of(L'\n');
    const int lines = 1 + int(std::count(typed->text.begin(), typed->text.end(), L'\n'));
    TextItem last = *typed;
    last.text = nl == std::wstring::npos ? typed->text : typed->text.substr(nl + 1);
    const float x = typed->pos.x + (last.text.empty() ? 0.0f : (measure_text(last), last.w));
    const float line_h = whole.h / float(lines);
    const float y = typed->pos.y + line_h * float(lines - 1);
    g.fill({int(x) + 1, int(y + line_h * 0.12f), int(x) + 1 + std::max(2, int(scale * 2)), int(y + line_h * 0.92f)},
           typed->colour);
  }
  if (s.ann.tool() == ShotTool::Eraser && inside(s.sel, s.cursor.x, s.cursor.y) && !inside(s.ui.bar, s.cursor.x, s.cursor.y) &&
      !inside(s.ui.gif_bar, s.cursor.x, s.cursor.y)) {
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
  if (!s.gif) {  // the screenshot's area can still be resized and moved
    paint_grips(g, s, s.sel);
    if (s.area.active()) paint_size_plate(g, s, s.sel, scale);
  }

  paint_toolbar(g, s.ui, s.ann.tool(), s.ann.doc().can_undo());
  if (s.gif) paint_gif_bar(g, s.ui, s.gb, s.gif_drag != GifHit::None ? s.gif_drag : s.gif_hover);
  paint_menu(g, s.ui, s.set);
  const bool busy = s.ann.busy() || s.gif_drag != GifHit::None;
  if (!s.toast.empty()) {
    paint_tip(g, s.ui, s.pal, s.toast, s.ui.bar);
  } else if (s.ui.hover_button >= 0 && !busy) {
    paint_tip(g, s.ui, s.pal, button_tip(Btn(s.ui.hover_button), s.gif), s.ui.buttons[size_t(s.ui.hover_button)]);
  } else if (s.gif && !busy && s.gif_hover != GifHit::None && s.gif_hover != GifHit::Body) {
    const RectI anchor = s.gif_hover == GifHit::Play  ? s.ui.gif_play
                         : s.gif_hover == GifHit::Low  ? s.ui.gif_low
                         : s.gif_hover == GifHit::High ? s.ui.gif_high
                                                       : s.ui.gif_strip;
    paint_tip(g, s.ui, s.pal, gif_tip(s.gif_hover), anchor);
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
  draw_items(g.target(), s.ann.doc().items(), nullptr, float(-r.l), float(-r.t));
  if (FAILED(g.end()) || !g.read_pixels(img.px)) return {};
  img.w = r.w();
  img.h = r.h();
  for (uint32_t& p : img.px) p |= 0xFF000000u;
  return img;
}

void close_shot(Shot& s);
void gif_action(Shot& s, Btn b);
void begin_editing(Shot& s, RectI sel);

void set_toast(Shot& s, const std::wstring& text) {
  s.toast = text;
  if (s.hwnd) SetTimer(s.hwnd, kToastTimer, 2200, nullptr);
  redraw(s);
}

// Typing ended (committed or dropped): the caret stops blinking.
void typing_ended(Shot& s) {
  if (s.hwnd) KillTimer(s.hwnd, kCaretTimer);
  redraw(s);
}

void commit_text(Shot& s) {
  if (s.ann.commit_text()) typing_ended(s);
}

// After a keystroke: the caret shows and its blink starts over.
void restart_caret(Shot& s) {
  if (!s.ann.caret_reset()) return;
  s.caret_on = true;
  if (s.hwnd) SetTimer(s.hwnd, kCaretTimer, 500, nullptr);
}

// ---- GIF editing -------------------------------------------------------------------------------------------------

// The annotations at `out` (the GIF's size; the selection scaled to it), premultiplied BGRA over transparency, or
// over `frame` (opaque, out-sized) when given. Empty when there is nothing to draw.
std::vector<uint32_t> gif_layer(const Shot& s, Size out, const std::vector<uint32_t>* frame) {
  std::vector<uint32_t> px;
  if ((!frame && !has_ink(s.ann.doc().items())) || out.w <= 0 || out.h <= 0 || s.sel.w() <= 0 || s.sel.h() <= 0) return px;
  Gfx g;
  if (!g.init_wic(UINT(out.w), UINT(out.h))) return px;
  g.begin();
  if (frame) {
    ComPtr<ID2D1Bitmap> b;
    const D2D1_BITMAP_PROPERTIES bp =
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (SUCCEEDED(g.target()->CreateBitmap(D2D1::SizeU(UINT(out.w), UINT(out.h)), frame->data(), UINT(out.w * 4), bp,
                                           &b)))
      g.target()->DrawBitmap(b.Get(), D2D1::RectF(0, 0, float(out.w), float(out.h)));
  }
  g.target()->SetTransform(D2D1::Matrix3x2F::Scale(float(out.w) / float(s.sel.w()), float(out.h) / float(s.sel.h())));
  draw_items(g.target(), s.ann.doc().items(), nullptr, float(-s.sel.l), float(-s.sel.t));
  g.target()->SetTransform(D2D1::Matrix3x2F::Identity());
  if (FAILED(g.end()) || !g.read_pixels(px)) px.clear();
  return px;
}

// The frame on show with the annotations, at the GIF's HIGH size (print, Google, the still a copy carries).
ShotImage gif_still(const Shot& s) {
  ShotImage img;
  std::vector<uint32_t> frame;
  const Size fs = s.clip.size();
  if (!s.clip.frame(s.gb.cur, frame)) return img;
  img.px = gif_layer(s, fs, &frame);
  if (img.px.empty()) return img;
  img.w = fs.w;
  img.h = fs.h;
  for (uint32_t& p : img.px) p |= 0xFF000000u;
  return img;
}

// `layer` (premultiplied) over `px` (opaque), in place.
void composite(std::vector<uint32_t>& px, const std::vector<uint32_t>& layer) {
  if (layer.size() != px.size()) return;
  for (size_t i = 0; i < px.size(); ++i) {
    const uint32_t o = layer[i], a = o >> 24;
    if (a == 0) continue;
    if (a == 255) {
      px[i] = o;
      continue;
    }
    const uint32_t p = px[i], k = 255 - a;
    uint32_t out = 0xFF000000u;
    for (int sh = 0; sh < 24; sh += 8) {
      const uint32_t c = ((o >> sh) & 0xFF) + (((p >> sh) & 0xFF) * k + 127) / 255;
      out |= std::min(c, 255u) << sh;
    }
    px[i] = out;
  }
}

constexpr wchar_t kNotKept[] = L"COPIED, BUT COULDN'T KEEP A FILE";

// Writes the trimmed GIF at the chosen quality to `path` on a worker thread; kMsgGifExported says how it went.
void start_export(Shot& s, Btn b, const std::wstring& path) {
  const GifQuality q = s.gb.quality;
  const Size full = s.clip.size(), out = gif_size(full, q);
  std::vector<uint32_t> layer = gif_layer(s, out, nullptr);  // drawn once, laid on every frame
  const std::vector<int> frames = export_frames(s.gb.first, s.gb.last, kGifCaptureFps, gif_fps(q));
  const std::vector<int> delays = frame_delays_cs(int(frames.size()), gif_fps(q));
  GifClip* clip = &s.clip;
  std::vector<GifRun> runs = merge_runs(frames, delays, [clip](int a, int c) { return clip->same(a, c); });
  s.job_btn = b;
  s.job_path = path;
  s.job_cancel = false;
  s.job_still = b == Btn::Copy ? gif_still(s) : ShotImage{};
  set_toast(s, L"MAKING THE GIF");
  const HWND hwnd = s.hwnd;
  std::atomic<bool>* cancel = &s.job_cancel;
  s.job = std::thread([hwnd, cancel, clip, path, full, out, layer = std::move(layer), runs = std::move(runs)] {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    std::vector<uint32_t> tmp;
    const bool ok = write_gif(
        path, out, runs,
        [&](int i, std::vector<uint32_t>& px) {
          if (out == full) {
            if (!clip->frame(runs[size_t(i)].frame, px)) return false;
          } else {
            if (!clip->frame(runs[size_t(i)].frame, tmp)) return false;
            px.resize(size_t(out.w) * size_t(out.h));
            scale_bgra(tmp.data(), full, full.w, px.data(), out);
          }
          composite(px, layer);
          return true;
        },
        [&](int done, int total) {
          if (*cancel) return false;
          PostMessageW(hwnd, kMsgGifProgress, WPARAM(done), LPARAM(total));
          return true;
        });
    if (com) CoUninitialize();
    PostMessageW(hwnd, kMsgGifExported, ok ? 1 : 0, 0);
  });
}

void export_done(Shot& s, bool ok) {
  if (s.job.joinable()) s.job.join();
  if (!ok) {
    set_toast(s, L"COULDN'T MAKE THE GIF");
    return;
  }
  switch (s.job_btn) {
    case Btn::Save: set_toast(s, L"SAVED"); break;
    case Btn::Copy:
      if (!copy_gif(s.hwnd, s.job_path, s.job_still)) set_toast(s, L"COULDN'T COPY");
      else if (s.keep_copied && !keep_shot_file(s.save_dir, gif_file_name(), s.job_path)) set_toast(s, kNotKept);
      else set_toast(s, L"COPIED");
      break;
    case Btn::Share:
      s.toast.clear();
      SetWindowPos(s.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      if (!share_file(s.hwnd, s.job_path, true)) set_toast(s, L"COULDN'T OPEN SHARING");
      redraw(s);
      break;
    default: break;
  }
  s.job_still = {};
}

void gif_action(Shot& s, Btn b) {
  if (s.job.joinable()) {
    set_toast(s, L"STILL MAKING THE GIF");
    return;
  }
  if (b == Btn::Print || b == Btn::Google) {  // these take a picture: the frame on show
    const ShotImage img = gif_still(s);
    if (img.px.empty()) {
      set_toast(s, L"COULDN'T MAKE THE IMAGE");
    } else if (b == Btn::Print) {
      if (print_image(s.hwnd, img)) set_toast(s, L"SENT TO THE PRINTER");
    } else {
      set_toast(s, search_google(s.hwnd, img) ? L"OPENING GOOGLE LENS IN YOUR BROWSER" : L"COULDN'T OPEN GOOGLE");
    }
    return;
  }
  if (b != Btn::Save && b != Btn::Copy && b != Btn::Share) return;
  std::wstring path;
  if (b == Btn::Save) {
    path = save_dialog(s.hwnd, shots_folder(s.save_dir), gif_file_name(), true);
    if (path.empty()) return;
  } else {
    path = gif_temp_path();
  }
  start_export(s, b, path);
}

void set_playing(Shot& s, bool on) {
  s.gb.playing = on;
  if (on) {
    if (s.gb.cur < s.gb.first || s.gb.cur >= s.gb.last) s.gb.cur = s.gb.first;
    SetTimer(s.hwnd, kPlayTimer, 1000 / kGifCaptureFps, nullptr);
  } else {
    KillTimer(s.hwnd, kPlayTimer);
  }
  redraw(s);
}

// The recording ended (STOP, the time limit, memory, the screen went away): the editor opens over the desktop as it
// is now, playing the GIF in the selection.
void finish_recording(Shot& s, GifRecorder::End why) {
  if (s.phase != Shot::Phase::Recording) return;
  if (s.recorder) {
    s.recorder->stop();  // safe while live drawing's code is on the stack: it only finishes and destroys windows
    if (s.recorder->in_use()) {
      // Delivered by live drawing's colour dialog loop (stop() has closed the dialog): the recorder is deleted, and
      // the editor opens, once that code has returned.
      PostMessageW(s.hwnd, kMsgGifDone, why, 0);
      return;
    }
    s.recorder.reset();
  }
  if (s.drawing) {
    // Live drawing may have changed the tool options in [shot] meanwhile: the editor goes on from them (and saves
    // them at close). The GIF's LOW / HIGH stays the editor's own.
    const GifQuality q = s.set.gif_quality;
    s.set = load_shot_settings(s.ini);
    s.set.gif_quality = q;
  }
  if (s.clip.count() == 0) {
    close_shot(s);
    return;
  }
  DwmFlush();
  ScreenGrab fresh;
  if (grab_screen(fresh) && fresh.virt.w() == s.grab.virt.w() && fresh.virt.h() == s.grab.virt.h()) {
    s.grab = std::move(fresh);
    s.screen.Reset();
  }
  play_shot_sound(Sound::GifStop, s.volume_gif);
  const int n = s.clip.count();
  s.gb = GifBarState{n, 0, 0, n - 1, false, s.set.gif_quality};
  begin_editing(s, s.sel);
  ShowWindow(s.hwnd, SW_SHOW);
  SetForegroundWindow(s.hwnd);
  set_playing(s, true);
  switch (why) {
    case GifRecorder::TimeUp: set_toast(s, L"STOPPED AT " + std::to_wstring(kGifMaxSeconds) + L" SECONDS"); break;
    case GifRecorder::Full: set_toast(s, L"STOPPED: OUT OF ROOM FOR MORE FRAMES"); break;
    case GifRecorder::SourceGone: set_toast(s, L"STOPPED: THE SCREEN CHANGED"); break;
    case GifRecorder::Failed: set_toast(s, L"STOPPED: RECORDING FAILED"); break;
    default: break;
  }
}

// A press on the timeline. True if it was one.
bool click_gif_bar(Shot& s, int x, int y) {
  const GifHit h = hit_gif_bar(s.ui, s.gb, x, y);
  switch (h) {
    case GifHit::None: return false;
    case GifHit::Play: set_playing(s, !s.gb.playing); return true;
    case GifHit::Low:
    case GifHit::High:
      s.gb.quality = s.set.gif_quality = h == GifHit::Low ? GifQuality::Low : GifQuality::High;
      redraw(s);
      return true;
    case GifHit::Strip:
    case GifHit::First:
    case GifHit::Last:
      set_playing(s, false);
      s.gif_drag = h;
      if (h == GifHit::Strip) s.gb.cur = std::clamp(gif_strip_frame(s.ui, s.gb.count, x), s.gb.first, s.gb.last);
      SetCapture(s.hwnd);
      redraw(s);
      return true;
    default: return true;  // the bar itself
  }
}

void drag_gif_bar(Shot& s, int x) {
  const int f = gif_strip_frame(s.ui, s.gb.count, x);
  if (s.gif_drag == GifHit::Strip) {
    s.gb.cur = std::clamp(f, s.gb.first, s.gb.last);
  } else if (s.gif_drag == GifHit::First) {
    s.gb.first = std::min(f, s.gb.last);
    s.gb.cur = s.gb.first;
  } else if (s.gif_drag == GifHit::Last) {
    s.gb.last = std::max(f, s.gb.first);
    s.gb.cur = s.gb.last;
  }
  clamp_trim(s.gb.count, s.gb.first, s.gb.last);
  redraw(s);
}

void step_frame(Shot& s, int d) {
  set_playing(s, false);
  s.gb.cur = std::clamp(s.gb.cur + d, s.gb.first, s.gb.last);
  redraw(s);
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
  if (s.ann.tool() == t) {
    // The same tool again: its menu folds away or comes back; the tool stays.
    if (s.ui.menu_tool == t) layout_menu(s.ui, ShotTool::None);
    else open_menu(s, t);
  } else {
    s.ann.set_tool(t);
    open_menu(s, t);
  }
  redraw(s);
}

// The toolbar (and the GIF timeline) for the selection, on the monitor under its centre.
void lay_out_toolbar(Shot& s) {
  const int cx = (s.sel.l + s.sel.r) / 2, cy = (s.sel.t + s.sel.b) / 2;
  const RectI screen = s.grab.monitors[size_t(monitor_at(s.grab, cx, cy))];
  layout_toolbar(s.ui, s.sel, screen, dpi_scale(s, cx, cy));
}

void begin_editing(Shot& s, RectI sel) {
  s.sel = sel;
  s.phase = Shot::Phase::Editing;
  s.ui.gif = s.gif;
  if (!s.gif) {
    s.area.set(sel);  // resized and moved from here on, in the editor
    play_shot_sound(Sound::Screenshot, s.volume_screenshot);
  }
  lay_out_toolbar(s);
  redraw(s);
}

// The screenshot editor's area follows an adjustment (a grip or a move), and the toolbar follows the area.
void follow_area(Shot& s) {
  const RectI a = *s.area.rect();
  const RectI clipped{std::max(a.l, 0), std::max(a.t, 0), std::min(a.r, s.grab.virt.w()),
                      std::min(a.b, s.grab.virt.h())};
  if (clipped.w() < 2 || clipped.h() < 2) return;
  s.sel = clipped;
  lay_out_toolbar(s);
  redraw(s);
}

// GIF mode: hides the window and records the selection (the recorder's border and bar show what is recorded).
void start_recording(Shot& s, RectI sel) {
  const RectI r = even_rect({sel.l + s.grab.virt.l, sel.t + s.grab.virt.t, sel.r + s.grab.virt.l, sel.b + s.grab.virt.t});
  if (r.w() < 2 || r.h() < 2) return;
  s.sel = {r.l - s.grab.virt.l, r.t - s.grab.virt.t, r.r - s.grab.virt.l, r.b - s.grab.virt.t};
  s.phase = Shot::Phase::Recording;
  s.pressed = s.record_pressed = false;
  if (GetCapture() == s.hwnd) ReleaseCapture();
  ShowWindow(s.hwnd, SW_HIDE);
  DwmFlush();  // the frozen screen is off the desktop before the first frame
  const std::vector<MonitorInfo> mons = enumerate_monitors(false);
  const CaptureTarget target{CaptureMode::Region, r, 0, 0, monitors_touching(r, mons)};
  s.recorder = std::make_unique<GifRecorder>();
  if (FAILED(s.recorder->start(target, s.theme, s.clip, s.hwnd, kMsgGifDone, s.drawing, s.ini))) {
    s.recorder.reset();
    s.phase = Shot::Phase::Selecting;
    ShowWindow(s.hwnd, SW_SHOW);
    SetForegroundWindow(s.hwnd);
    set_toast(s, L"COULDN'T START RECORDING");
    return;
  }
  play_shot_sound(Sound::GifStart, s.volume_gif);  // a GIF has no sound track: it can't end up in the clip
}

void enter_editing(Shot& s, RectI sel) {
  s.pressed = false;
  sel = {std::max(sel.l, 0), std::max(sel.t, 0), std::min(sel.r, s.grab.virt.w()), std::min(sel.b, s.grab.virt.h())};
  if (sel.w() < 2 || sel.h() < 2) return;
  if (s.gif) start_recording(s, sel);
  else begin_editing(s, sel);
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
      if (s.ann.undo()) redraw(s);
      return;
    case Btn::Close: close_shot(s); return;
    default: break;
  }
  if (s.gif) {
    gif_action(s, b);
    return;
  }
  const ShotImage img = export_image(s);
  if (img.px.empty()) {
    set_toast(s, L"COULDN'T MAKE THE IMAGE");
    return;
  }
  switch (b) {
    case Btn::Save: {
      const std::wstring path = save_as(s.hwnd, img, shots_folder(s.save_dir), shot_file_name());
      if (!path.empty()) set_toast(s, L"SAVED");
      break;
    }
    case Btn::Copy:
      if (std::vector<uint8_t> png; !copy_image(s.hwnd, img, &png)) set_toast(s, L"COULDN'T COPY");
      else if (s.keep_copied && !keep_shot(s.save_dir, shot_file_name(), png)) set_toast(s, kNotKept);
      else if (closes_editor(b)) close_shot(s);  // like Lightshot: the copied picture is what the user came for
      else set_toast(s, L"COPIED");
      break;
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
  const Rgb cur = colour_value(s.set, s.ann.tool());
  CHOOSECOLORW cc{};
  cc.lStructSize = sizeof cc;
  cc.hwndOwner = s.hwnd;
  cc.rgbResult = RGB(cur.r, cur.g, cur.b);
  cc.lpCustColors = custom;
  cc.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (ChooseColorW(&cc)) {
    set_colour(s.set, s.ann.tool(), {GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult)});
    s.ann.sync_text_style();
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
      s.ann.sync_text_style();
      redraw(s);
      return true;
    case UiHit::Slider:
      s.slider_drag = true;
      s.slider_row = h.row;
      set_slider(s.set, s.ui.menu_tool, h.row, h.value);
      s.ann.sync_text_style();
      SetCapture(s.hwnd);
      redraw(s);
      return true;
    case UiHit::Swatch:
      set_colour(s.set, s.ui.menu_tool, swatch(h.index));
      s.ann.sync_text_style();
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
      s.ann.sync_text_style();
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
  if (!s.ann.press(pf(x, y))) return;
  restart_caret(s);
  if (s.hwnd && s.ann.tool() != ShotTool::Text) SetCapture(s.hwnd);
  redraw(s);
}

void move_tool(Shot& s, int x, int y, bool shift) {
  s.ann.move(pf(x, y), shift);
  redraw(s);
}

void end_tool(Shot& s, int x, int y) {
  s.ann.release(pf(x, y));
  if (GetCapture() == s.hwnd) ReleaseCapture();
  redraw(s);
}

// The GIF picker: records the settled area.
void confirm_area(Shot& s) {
  if (gif_area_settled(s)) enter_editing(s, *s.area.rect());
}

// A press in the picker: on a settled area's grips or inside it, an adjustment; on [ RECORD ], recording once the
// button is released over it; anywhere else, a click or the start of a new drag.
void select_down(Shot& s, int x, int y) {
  SetCapture(s.hwnd);
  const PointI p{x, y};
  if (inside(record_rect(s, s.gfx), x, y)) {
    s.record_pressed = true;
    redraw(s);
    return;
  }
  if (s.area.hit(p, grip_hit_size(s)) != RegionSelect::Press::NewDrag) {
    s.area.press(p, grip_hit_size(s));
    redraw(s);
    return;
  }
  s.pressed = true;
  s.off_area = s.area.rect().has_value();
  s.down = {x, y};
}

void select_move(Shot& s, int x, int y) {
  const PointI p{x, y};
  if (s.area.active()) {
    s.area.move(p);
  } else if (s.pressed && std::abs(x - s.down.x) + std::abs(y - s.down.y) > 4) {
    s.pressed = false;
    s.area.press({s.down.x, s.down.y}, grip_hit_size(s));  // a new drag: the press was off the area
    s.area.move(p);
  } else if (!s.pressed && !s.area.rect()) {
    s.hover_win = window_or_monitor_at(s.grab, x, y);
  }
  const bool rh = inside(record_rect(s, s.gfx), x, y);
  if (rh != s.record_hover) s.record_hover = rh;
  redraw(s);
}

void select_up(Shot& s, int x, int y) {
  const bool record = s.record_pressed, click = s.pressed, off_area = s.off_area;
  s.record_pressed = s.pressed = s.off_area = false;
  const bool dragged = s.area.active(), new_drag = s.area.new_drag();
  if (dragged) s.area.release({x, y});
  if (GetCapture() == s.hwnd) ReleaseCapture();  // only now: losing the mouse ends a drag where it was last seen
  if (record) {
    if (inside(record_rect(s, s.gfx), x, y)) confirm_area(s);
    redraw(s);
    return;
  }
  if (dragged && (!new_drag || s.area.confirmable())) {
    // An adjustment (undone if it left the area too small), or a new area: a GIF's waits for Enter or [ RECORD ],
    // a screenshot's opens the editor, where it is adjusted.
    if (new_drag && !s.gif) enter_editing(s, *s.area.rect());
    redraw(s);
    return;
  }
  if (!dragged && !click) return;
  // A click, or a drag too small to make an area.
  if (off_area || s.area.rect()) {  // off a settled area, it lets the area go
    s.area.clear();
    s.hover_win = window_or_monitor_at(s.grab, x, y);
    redraw(s);
    return;
  }
  enter_editing(s, window_or_monitor_at(s.grab, x, y));
}

void on_key(Shot& s, UINT vk) {
  const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
  if (s.phase == Shot::Phase::Selecting) {
    if (vk == VK_ESCAPE) close_shot(s);
    else if (vk == VK_RETURN && gif_area_settled(s)) confirm_area(s);
    else if (s.area.active()) return;  // mid-drag
    else if (vk == VK_SPACE || vk == VK_RETURN)
      enter_editing(s, s.grab.monitors[size_t(monitor_at(s.grab, s.cursor.x, s.cursor.y))]);
    else if (ctrl && vk == 'A') enter_editing(s, {0, 0, s.grab.virt.w(), s.grab.virt.h()});
    return;
  }
  if (s.gif && !s.ann.typing() && !ctrl) {
    if (vk == VK_SPACE) {
      set_playing(s, !s.gb.playing);
      return;
    }
    if (vk == VK_LEFT || vk == VK_RIGHT) {
      step_frame(s, vk == VK_LEFT ? -1 : 1);
      return;
    }
  }
  if (vk == VK_ESCAPE) {
    if (s.ann.typing()) commit_text(s);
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
      // While typing, undo (with or without Shift) drops the text being typed.
      if (s.ann.typing()) {
        s.ann.undo();
        typing_ended(s);
      } else if (shift ? s.ann.redo() : s.ann.undo()) {
        redraw(s);
      }
      break;
    case 'Y':
      if (s.ann.typing()) {
        s.ann.redo();  // commits the text first
        typing_ended(s);
      } else if (s.ann.redo()) {
        redraw(s);
      }
      break;
    case 'V':
      if (s.ann.typing() && OpenClipboard(s.hwnd)) {
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
          if (const wchar_t* t = static_cast<const wchar_t*>(GlobalLock(h))) {
            s.ann.paste(t);
            GlobalUnlock(h);
          }
        }
        CloseClipboard();
        restart_caret(s);
        redraw(s);
      }
      break;
  }
}

void on_char(Shot& s, wchar_t c) {
  if (!s.ann.type(c)) return;
  restart_caret(s);
  redraw(s);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Shot* sp = g_shot;
  if (!sp || !sp->hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
  Shot& s = *sp;
  switch (msg) {
    case WM_SETCURSOR: {
      if (LOWORD(lp) != HTCLIENT) break;
      const PointI p{s.cursor.x, s.cursor.y};
      LPCWSTR c = IDC_ARROW;
      if (s.phase == Shot::Phase::Selecting) {
        if (inside(record_rect(s, s.gfx), p.x, p.y)) c = IDC_HAND;
        else {
          SetCursor(load_pick_cursor(s.area.cursor_at(p, grip_hit_size(s))));
          return TRUE;
        }
      } else if (hit_ui(s.ui, s.set, s.cursor.x, s.cursor.y).kind != UiHit::None ||
                 hit_gif_bar(s.ui, s.gb, s.cursor.x, s.cursor.y) != GifHit::None) {
        c = IDC_HAND;
      } else if (!s.gif && s.phase == Shot::Phase::Editing &&
                 (s.area.active() || s.area.hit(p, grip_hit_size(s)) == RegionSelect::Press::Grip ||
                  (s.ann.tool() == ShotTool::None && inside(s.sel, p.x, p.y)))) {
        SetCursor(load_pick_cursor(s.area.cursor_at(p, grip_hit_size(s))));
        return TRUE;
      } else if (inside(s.sel, s.cursor.x, s.cursor.y)) {
        if (s.ann.tool() == ShotTool::Text) c = IDC_IBEAM;
        else if (s.ann.tool() != ShotTool::None) c = IDC_CROSS;
      }
      SetCursor(LoadCursorW(nullptr, c));
      return TRUE;
    }
    case WM_MOUSEMOVE: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      s.cursor = {x, y};
      if (s.phase == Shot::Phase::Selecting) {
        select_move(s, x, y);
        return 0;
      }
      if (s.area.active()) {  // the screenshot editor's area, by a grip or moved
        s.area.move({x, y});
        follow_area(s);
        return 0;
      }
      if (s.gif_drag != GifHit::None) {
        drag_gif_bar(s, x);
        return 0;
      }
      if (s.slider_drag) {
        set_slider(s.set, s.ui.menu_tool, s.slider_row, slider_value_at(s.ui, s.slider_row, x));
        s.ann.sync_text_style();
        redraw(s);
        return 0;
      }
      if (s.ann.busy()) {
        move_tool(s, x, y, (wp & MK_SHIFT) != 0);
        return 0;
      }
      const UiHit h = hit_ui(s.ui, s.set, x, y);
      const int hb = h.kind == UiHit::Button ? h.index : -1;
      const bool changed = hb != s.ui.hover_button || h.kind != s.ui.hover.kind || h.index != s.ui.hover.index ||
                           h.row != s.ui.hover.row;
      const GifHit gh = h.kind == UiHit::None ? hit_gif_bar(s.ui, s.gb, x, y) : GifHit::None;
      const bool gif_changed = gh != s.gif_hover;
      s.ui.hover = h;
      s.ui.hover_button = hb;
      s.gif_hover = gh;
      if (changed || gif_changed || s.ann.tool() == ShotTool::Eraser) redraw(s);
      return 0;
    }
    case WM_LBUTTONDOWN: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      s.cursor = {x, y};
      if (s.phase == Shot::Phase::Selecting) {
        select_down(s, x, y);
        return 0;
      }
      if (s.phase != Shot::Phase::Editing) return 0;
      if (click_ui(s, x, y)) return 0;
      if (s.gif && click_gif_bar(s, x, y)) return 0;
      if (!s.gif) {
        // The area's grips resize it from any tool; with no tool, a drag inside moves it.
        const RegionSelect::Press h = s.area.hit({x, y}, grip_hit_size(s));
        if (h == RegionSelect::Press::Grip || (h == RegionSelect::Press::Move && s.ann.tool() == ShotTool::None)) {
          commit_text(s);
          s.area.press({x, y}, grip_hit_size(s));
          SetCapture(hwnd);
          redraw(s);
          return 0;
        }
      }
      if (inside(s.sel, x, y) && s.ann.tool() != ShotTool::None) {
        start_tool(s, x, y);
      } else if (!s.gif && s.ann.tool() == ShotTool::None && !s.ann.doc().can_undo() && s.ann.doc().items().empty() &&
                 !inside(s.sel, x, y)) {
        // Nothing drawn yet: a drag outside starts a new selection.
        s.phase = Shot::Phase::Selecting;
        s.area.clear();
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
      } else if (s.area.active()) {
        s.area.release({x, y});
        if (GetCapture() == hwnd) ReleaseCapture();
        follow_area(s);
      } else if (s.gif_drag != GifHit::None) {
        s.gif_drag = GifHit::None;
        if (GetCapture() == hwnd) ReleaseCapture();
        redraw(s);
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
      } else if (s.ann.typing()) {
        commit_text(s);
      } else if (s.ann.tool() != ShotTool::None) {  // right-click puts the tool down
        s.ann.set_tool(ShotTool::None);
        layout_menu(s.ui, ShotTool::None);
        redraw(s);
      }
      return 0;
    case WM_CAPTURECHANGED:
      // The window lost the mouse mid-drag without a button-up: finish the stroke, or the area's drag, where the
      // pointer was last seen.
      if (reinterpret_cast<HWND>(lp) == hwnd) return 0;
      if (s.ann.busy()) {
        s.ann.release(pf(s.cursor.x, s.cursor.y));
        redraw(s);
      }
      if (s.area.active()) {
        if (s.phase == Shot::Phase::Selecting && !s.gif && s.area.new_drag()) {
          s.area.clear();  // a screenshot's area half dragged: dropped, as if never started
        } else {
          s.area.release({s.cursor.x, s.cursor.y});
          if (s.phase == Shot::Phase::Editing) follow_area(s);
        }
        redraw(s);
      }
      s.pressed = s.record_pressed = s.off_area = false;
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
      } else if (wp == kPlayTimer) {
        if (s.gb.playing) {
          s.gb.cur = s.gb.cur >= s.gb.last || s.gb.cur < s.gb.first ? s.gb.first : s.gb.cur + 1;
          redraw(s);
        }
      }
      return 0;
    case kMsgGifDone:
      finish_recording(s, GifRecorder::End(wp));
      return 0;
    case WM_JAVIL_STOP:  // the GIF hotkey again: stop recording, or come to the front
      if (s.phase == Shot::Phase::Recording) finish_recording(s, GifRecorder::Stopped);
      else SetForegroundWindow(hwnd);
      return 0;
    case kMsgGifProgress:
      if (s.job.joinable() && lp > 0)
        set_toast(s, L"MAKING THE GIF  " + std::to_wstring(int(wp * 100 / WPARAM(lp))) + L"%");
      return 0;
    case kMsgGifExported:
      export_done(s, wp != 0);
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
      KillTimer(hwnd, kPlayTimer);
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
  s.theme = s.ui.theme = settings.theme;
  s.drawing = settings.drawing;
  s.volume_screenshot = settings.sound_screenshot;
  s.volume_gif = settings.sound_gif;
  s.ini = settings_path();
  s.set = load_shot_settings(s.ini);
  s.keep_copied = settings.keep_copied_shots;
  s.save_dir = choose_save_dir(settings.save_dir, default_save_dir(), ensure_dir).dir;
}

}  // namespace

namespace {

int run_editor(bool gif, int symbol) {
  const wchar_t* cls = gif ? kGifClass : kShotClass;
  if (HWND existing = FindWindowW(cls, nullptr)) {  // one at a time; the GIF hotkey again stops a recording
    if (gif) PostMessageW(existing, WM_JAVIL_STOP, 0, 0);
    else SetForegroundWindow(existing);
    return 0;
  }
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  int rc = 1;
  {
    Shot s;
    s.gif = gif;
    s.symbol = symbol;
    g_shot = &s;
    // The screen is frozen first, before any window of ours exists.
    if (grab_screen(s.grab)) {
      s.area = RegionSelect(CaptureMode::Desktop, grab_monitors(s.grab), 4);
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
      wc.lpszClassName = cls;
      if (RegisterClassExW(&wc)) {
        HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, gif ? L"javil GIF" : L"javil screenshot", WS_POPUP,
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

}  // namespace

int run_shot(int symbol) { return run_editor(false, symbol); }
int run_gif(int symbol) { return run_editor(true, symbol); }

std::wstring record_gif_file(const std::wstring& path, RectI rect, double seconds, GifQuality q,
                             const std::wstring& settings_ini) {
  const RectI r = even_rect(rect);
  const std::vector<MonitorInfo> mons = enumerate_monitors(false);
  const CaptureTarget target{CaptureMode::Region, r, 0, 0, monitors_touching(r, mons)};
  if (target.monitors.empty()) return L"failed: the rect is on no monitor";
  HWND sink = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr),
                              nullptr);
  GifClip clip;
  GifRecorder rec;
  const HRESULT hr = rec.start(target, load_settings(settings_ini.empty() ? settings_path() : settings_ini).theme, clip, sink, kMsgGifDone);
  if (FAILED(hr)) {
    if (sink) DestroyWindow(sink);
    wchar_t buf[64];
    swprintf_s(buf, L"failed hr=%08X", unsigned(hr));
    return buf;
  }
  const ULONGLONG end = GetTickCount64() + ULONGLONG(seconds * 1000);
  WPARAM why = GifRecorder::Stopped;
  for (bool done = false; !done && GetTickCount64() < end;) {
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.hwnd == sink && msg.message == kMsgGifDone) {
        why = msg.wParam;
        done = true;
      }
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  rec.stop();
  if (sink) DestroyWindow(sink);
  const int n = clip.count();
  if (n == 0) return L"failed: no frames";
  const Size full = clip.size(), out = gif_size(full, q);
  const std::vector<int> frames = export_frames(0, n - 1, kGifCaptureFps, gif_fps(q));
  const std::vector<GifRun> runs = merge_runs(frames, frame_delays_cs(int(frames.size()), gif_fps(q)),
                                              [&](int a, int b) { return clip.same(a, b); });
  std::vector<uint32_t> tmp;
  const bool ok = write_gif(path, out, runs, [&](int i, std::vector<uint32_t>& px) {
    if (out == full) return clip.frame(runs[size_t(i)].frame, px);
    if (!clip.frame(runs[size_t(i)].frame, tmp)) return false;
    px.resize(size_t(out.w) * size_t(out.h));
    scale_bgra(tmp.data(), full, full.w, px.data(), out);
    return true;
  });
  if (!ok) return L"failed: couldn't write the GIF";
  return L"saved=" + path + L" frames=" + std::to_wstring(n) + L" written=" + std::to_wstring(runs.size()) +
         L" out=" + std::to_wstring(out.w) + L"x" + std::to_wstring(out.h) + L" fps=" + std::to_wstring(gif_fps(q)) +
         L" stored=" + std::to_wstring(clip.bytes() >> 10) + L"KB end=" + std::to_wstring(why);
}

bool render_shot_png(const std::wstring& path, ThemeId theme, float scale, int symbol, const std::wstring& tool, bool gif) {
  Shot s;
  s.symbol = symbol;
  s.gif = gif;
  const int w = int(1600 * scale), h = int(1000 * scale);
  s.grab.virt = {0, 0, w, h};
  s.grab.monitors = {{0, 0, w, h}};
  s.grab.monitor_dpi = {UINT(96 * scale)};
  s.area = RegionSelect(CaptureMode::Desktop, grab_monitors(s.grab), 4);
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
  s.theme = s.ui.theme = theme;
  s.cursor = {int(600 * scale), int(400 * scale)};
  s.set = ShotSettings{};
  const RectI sel{int(260 * scale), int(200 * scale), int(1240 * scale), int(700 * scale)};
  if (gif) {
    // A made-up recording: the selected part of the desktop with a ball rolling across it.
    const Size fs = gif_size({sel.w(), sel.h()}, GifQuality::High);
    s.clip.reset(fs);
    std::vector<uint32_t> crop(size_t(sel.w()) * size_t(sel.h())), frame(size_t(fs.w) * size_t(fs.h));
    for (int y = 0; y < sel.h(); ++y)
      std::copy_n(s.grab.px.begin() + ptrdiff_t(size_t(sel.t + y) * size_t(w) + size_t(sel.l)), sel.w(),
                  crop.begin() + ptrdiff_t(size_t(y) * size_t(sel.w())));
    scale_bgra(crop.data(), {sel.w(), sel.h()}, sel.w(), frame.data(), fs);
    for (int i = 0; i < 45; ++i) {
      std::vector<uint32_t> f = frame;
      const int cx = fs.w / 8 + i * (fs.w * 3 / 4) / 44, cy = fs.h * 3 / 4, r = fs.h / 14;
      for (int y = cy - r; y <= cy + r; ++y)
        for (int x = cx - r; x <= cx + r; ++x)
          if (x >= 0 && y >= 0 && x < fs.w && y < fs.h && (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r)
            f[size_t(y) * size_t(fs.w) + size_t(x)] = 0xFFE53935u;
      s.clip.add(f);
    }
    s.gb = GifBarState{45, 18, 4, 40, true, GifQuality::High};
    begin_editing(s, sel);
  } else {
    enter_editing(s, sel);
  }

  // Sample annotations: each brush, a highlighter, an arrow, shapes and text.
  auto stroke = [&](BrushType b, float y0, Rgb c, float size) {
    Stroke st;
    st.brush = b;
    st.size = size * scale;
    st.colour = c;
    for (int i = 0; i <= 24; ++i)
      st.pts.push_back({(300 + i * 12) * scale, (y0 + 18 * std::sin(i * 0.5f)) * scale});
    s.ann.add(st);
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
  s.ann.add(hl);
  Shape arrow;
  arrow.kind = ShapeKind::Arrow;
  arrow.a = {700 * scale, 600 * scale};
  arrow.b = {900 * scale, 460 * scale};
  arrow.thickness = 5 * scale;
  arrow.colour = swatch(3);
  s.ann.add(arrow);
  Shape rect;
  rect.kind = ShapeKind::RoundedRect;
  rect.line = LineStyle::Dashed;
  rect.a = {700 * scale, 250 * scale};
  rect.b = {950 * scale, 380 * scale};
  rect.thickness = 3 * scale;
  rect.colour = swatch(6);
  s.ann.add(rect);
  Shape star;
  star.kind = ShapeKind::Star;
  star.filled = true;
  star.a = {1000 * scale, 260 * scale};
  star.b = {1140 * scale, 390 * scale};
  star.colour = swatch(4);
  star.opacity = 0.8f;
  s.ann.add(star);
  TextItem t;
  t.pos = {980 * scale, 560 * scale};
  t.text = L"Look here";
  t.font = L"Segoe UI";
  t.size = 32 * scale;
  t.bold = true;
  t.colour = swatch(3);
  measure_text(t);
  s.ann.add(t);
  if (tool == L"eraser") {  // erased: a drag down through the brushes, one across the star, a click on the text,
    // then a stroke drawn afterwards across the first, which shows in full
    auto mark = [&](std::vector<PointF> pts) {
      for (PointF& p : pts) p = {p.x * scale, p.y * scale};
      s.ann.add(EraseMark{std::move(pts), s.set.eraser.size * scale});
    };
    mark({{420, 230}, {420, 545}});
    mark({{1010, 270}, {1130, 380}});
    mark({{1030, 580}});
    Stroke after;
    after.size = 5 * scale;
    after.colour = swatch(4);
    after.pts = {{380 * scale, 480 * scale}, {460 * scale, 480 * scale}};
    s.ann.add(after);
  }

  const std::pair<const wchar_t*, ShotTool> tools[] = {{L"draw", ShotTool::Draw},   {L"marker", ShotTool::Marker},
                                                       {L"text", ShotTool::Text},   {L"shape", ShotTool::Shape},
                                                       {L"eraser", ShotTool::Eraser}};
  for (const auto& [key, t2] : tools)
    if (tool == key) {
      s.ann.set_tool(t2);
      layout_menu(s.ui, t2);
      s.ui.menu_open = 1.0f;
    }
  if (tool == L"fonts") {  // the Text menu with its font list open
    s.ann.set_tool(ShotTool::Text);
    layout_menu(s.ui, ShotTool::Text);
    s.ui.menu_open = 1.0f;
    s.ui.fonts = installed_fonts(&s.ui.symbol_fonts);
    open_font_list(s.ui, s.set.text.font);
  }
  s.ui.hover_button = int(Btn::Save);
  if (tool == L"pick") {  // the picker with the area settled: for a GIF, its grips and [ RECORD ]
    layout_menu(s.ui, ShotTool::None);
    s.phase = Shot::Phase::Selecting;
    s.area.set(sel);
  }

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
