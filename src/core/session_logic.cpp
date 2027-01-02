#include "core/session_logic.h"

#include <algorithm>
#include <cwchar>

#include "core/format.h"

namespace javil {

namespace {

void copy_path(RecordResultMsg& r, std::wstring_view path) {
  const size_t n = path.size() < MAX_PATH ? path.size() : MAX_PATH - 1;
  wmemcpy(r.path, path.data(), n);
  r.path[n] = L'\0';
}

}  // namespace

std::wstring control_bar_label(int64_t elapsed_ms) { return L"REC " + format_duration(elapsed_ms); }
std::wstring control_bar_marked(const std::wstring& label) {
  std::wstring s = L"MARKED";
  s.resize(label.size(), L' ');
  return s;
}
std::wstring control_bar_stop_label() { return L"[ STOP ]"; }
std::wstring control_bar_draw_label() { return L"[ DRAW ]"; }
std::wstring control_bar_draw_part(bool offered, bool withdrawn) {
  const std::wstring part = control_bar_draw_label() + L"  ";
  if (offered) return part;
  return withdrawn ? std::wstring(part.size(), L' ') : std::wstring();
}

bool rec_dot_on(int64_t elapsed_ms, bool animate) {
  return !animate || elapsed_ms < 0 || (elapsed_ms / 500) % 2 == 0;
}

unsigned ms_to_next_tick(int64_t elapsed_ms, bool animate) {
  if (elapsed_ms < 0) elapsed_ms = 0;
  const int64_t step = animate ? 500 : 1000;
  return unsigned(step - elapsed_ms % step);
}

int64_t clip_duration_ms(int64_t frames, int fps) {
  if (fps <= 0 || frames <= 0) return 0;
  return frames * 1000 / fps;
}

RecordResultMsg cancelled_result() { return {}; }

RecordResultMsg failed_result(uint32_t warnings, std::wstring_view path) {
  RecordResultMsg r{};
  r.warnings = warnings | RecorderFailed;
  copy_path(r, path);
  return r;
}

RecordResultMsg saved_result(std::wstring_view path, uint32_t warnings, int64_t duration_ms, uint64_t bytes,
                             EncodeChoice choice) {
  RecordResultMsg r{};
  r.ok = 1;
  r.warnings = warnings;
  r.duration_ms = duration_ms;
  r.bytes = bytes;
  r.out_w = choice.out.w;
  r.out_h = choice.out.h;
  r.fps = choice.fps;
  copy_path(r, path);
  return r;
}

PointI drawing_origin(const CaptureTarget& t, RectI window_bounds) {
  const RectI r = t.mode == CaptureMode::Window ? window_bounds : t.rect;
  return {r.l, r.t};
}

RectI live_toolbar_area(RectI area, RectI monitor) {
  const RectI in{std::max(area.l, monitor.l), std::max(area.t, monitor.t), std::min(area.r, monitor.r),
                 std::min(area.b, monitor.b)};
  return in.w() > 0 && in.h() > 0 ? in : monitor;
}

KeyboardTo keyboard_after_drawing(bool ours, bool before_alive) {
  if (!ours) return KeyboardTo::Stay;
  return before_alive ? KeyboardTo::Before : KeyboardTo::Next;
}

}  // namespace javil
