#include "core/video_logic.h"

#include <algorithm>
#include <cwchar>

#include "core/format.h"

namespace javil {

int64_t tick_at(int64_t qpc_now, int64_t qpc_start, int64_t freq, int fps) {
  if (qpc_now < qpc_start || freq <= 0 || fps <= 0) return -1;
  return (qpc_now - qpc_start) * fps / freq;
}

int64_t tick_due_qpc(int64_t tick, int64_t qpc_start, int64_t freq, int fps) {
  return qpc_start + (tick * freq + fps - 1) / fps;
}

int64_t tick_time_100ns(int64_t tick, int fps) { return tick * 10'000'000 / fps; }

int64_t tick_duration_100ns(int fps) { return 10'000'000 / fps; }

int64_t catch_up_from(int64_t next, int64_t now, int64_t max_repeats) {
  return max_repeats < 0 || now - next <= max_repeats ? next : now;
}

uint32_t write_failure_warning(int32_t hr) { return hr < 0 ? uint32_t(DiskFull) : 0u; }

std::optional<CanvasCopy> monitor_copy(RectI monitor, RectI target, Size texture) {
  const RectI inter{std::max(monitor.l, target.l), std::max(monitor.t, target.t), std::min(monitor.r, target.r),
                    std::min(monitor.b, target.b)};
  RectI src{inter.l - monitor.l, inter.t - monitor.t, inter.r - monitor.l, inter.b - monitor.t};
  src.r = std::min(src.r, texture.w);
  src.b = std::min(src.b, texture.h);
  if (src.r <= src.l || src.b <= src.t) return std::nullopt;
  return CanvasCopy{src, {inter.l - target.l, inter.t - target.t}};
}

namespace {

// A whole decimal int (optional leading '-'), nothing else.
std::optional<int> parse_int(std::wstring_view s) {
  const bool neg = s.starts_with(L'-');
  if (neg) s.remove_prefix(1);
  if (s.empty() || s.size() > 7) return std::nullopt;  // |v| < 10'000'000
  int v = 0;
  for (wchar_t c : s) {
    if (c < L'0' || c > L'9') return std::nullopt;
    v = v * 10 + (c - L'0');
  }
  return neg ? -v : v;
}

}  // namespace

std::optional<TargetSpec> parse_target_spec(std::wstring_view spec) {
  const size_t colon = spec.find(L':');
  if (colon == std::wstring_view::npos) return std::nullopt;
  const std::wstring_view kind = spec.substr(0, colon), value = spec.substr(colon + 1);
  TargetSpec t{};
  if (kind == L"monitor") {
    const auto i = parse_int(value);
    if (!i || *i < 0) return std::nullopt;
    t.kind = TargetSpec::Kind::Monitor;
    t.monitor = size_t(*i);
    return t;
  }
  if (kind == L"rect") {
    int v[4];
    std::wstring_view rest = value;
    for (int k = 0; k < 4; ++k) {
      const size_t comma = rest.find(L',');
      if ((k < 3) != (comma != std::wstring_view::npos)) return std::nullopt;
      const auto n = parse_int(rest.substr(0, comma));
      if (!n) return std::nullopt;
      v[k] = *n;
      rest = k < 3 ? rest.substr(comma + 1) : std::wstring_view{};
    }
    t.kind = TargetSpec::Kind::Rect;
    t.rect = {v[0], v[1], v[2], v[3]};
    if (t.rect.w() <= 0 || t.rect.h() <= 0) return std::nullopt;
    return t;
  }
  if (kind == L"window") {
    std::wstring_view hex = value;
    if (hex.starts_with(L"0x") || hex.starts_with(L"0X")) hex.remove_prefix(2);
    if (hex.empty() || hex.size() > 16) return std::nullopt;
    uint64_t h = 0;
    for (wchar_t c : hex) {
      int d = -1;
      if (c >= L'0' && c <= L'9') d = c - L'0';
      else if (c >= L'a' && c <= L'f') d = c - L'a' + 10;
      else if (c >= L'A' && c <= L'F') d = c - L'A' + 10;
      if (d < 0) return std::nullopt;
      h = h * 16 + uint64_t(d);
    }
    if (h == 0) return std::nullopt;
    t.kind = TargetSpec::Kind::Window;
    t.hwnd = h;
    return t;
  }
  return std::nullopt;
}

std::wstring format_record_result(const std::wstring& path, Size out, int fps, uint32_t warnings, bool audio) {
  wchar_t tail[96];
  std::swprintf(tail, 96, L" out=%dx%d fps=%d warnings=0x%x audio=%d", out.w, out.h, fps, unsigned(warnings),
                audio ? 1 : 0);
  return L"saved=" + path + tail;
}

}  // namespace javil
