#include "core/gif_logic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace javil {

int gif_fps(GifQuality q) { return q == GifQuality::Low ? 10 : 15; }
int gif_long_side(GifQuality q) { return q == GifQuality::Low ? 640 : 1280; }

Size gif_size(Size src, GifQuality q) {
  const int lim = gif_long_side(q);
  const int longest = std::max(src.w, src.h);
  if (longest <= lim) return {std::max(src.w, 1), std::max(src.h, 1)};
  const double k = double(lim) / double(longest);
  return {std::max(1, int(std::lround(src.w * k))), std::max(1, int(std::lround(src.h * k)))};
}

std::vector<int> export_frames(int first, int last, int src_fps, int out_fps) {
  std::vector<int> out;
  if (last < first || src_fps <= 0 || out_fps <= 0) return out;
  const int n = last - first + 1;
  const int count = std::max(1, int(std::lround(double(n) * out_fps / src_fps)));
  out.reserve(size_t(count));
  for (int k = 0; k < count; ++k) out.push_back(std::min(last, first + int(int64_t(k) * src_fps / out_fps)));
  return out;
}

std::vector<int> frame_delays_cs(int count, int fps) {
  std::vector<int> d;
  if (count <= 0 || fps <= 0) return d;
  auto at = [fps](int64_t k) { return int((k * 200 + fps) / (2 * fps)); };  // round(k * 100 / fps)
  for (int k = 0; k < count; ++k) d.push_back(at(k + 1) - at(k));
  return d;
}

std::vector<GifRun> merge_runs(const std::vector<int>& frames, const std::vector<int>& delays,
                               const std::function<bool(int, int)>& same) {
  std::vector<GifRun> runs;
  for (size_t i = 0; i < frames.size() && i < delays.size(); ++i) {
    if (!runs.empty() && same(runs.back().frame, frames[i])) runs.back().delay_cs += delays[i];
    else runs.push_back({frames[i], delays[i]});
  }
  return runs;
}

int frame_at_ms(int64_t ms) { return ms <= 0 ? 0 : int(ms * kGifCaptureFps / 1000); }
int64_t frame_time_ms(int i) { return int64_t(i) * 1000 / kGifCaptureFps; }

std::wstring gif_time(int64_t ms) {
  ms = std::max<int64_t>(ms, 0);
  wchar_t b[32];
  std::swprintf(b, 32, L"%d:%02d.%d", int(ms / 60000), int(ms / 1000 % 60), int(ms / 100 % 10));
  return b;
}

void clamp_trim(int count, int& first, int& last) {
  const int top = std::max(count - 1, 0);
  first = std::clamp(first, 0, top);
  last = std::clamp(last, first, top);
}

void scale_bgra(const uint32_t* src, Size s, int src_stride, uint32_t* dst, Size d) {
  if (s.w <= 0 || s.h <= 0 || d.w <= 0 || d.h <= 0) return;
  for (int dy = 0; dy < d.h; ++dy) {
    const int y0 = int(int64_t(dy) * s.h / d.h);
    const int y1 = std::max(y0 + 1, int(int64_t(dy + 1) * s.h / d.h));
    for (int dx = 0; dx < d.w; ++dx) {
      const int x0 = int(int64_t(dx) * s.w / d.w);
      const int x1 = std::max(x0 + 1, int(int64_t(dx + 1) * s.w / d.w));
      uint32_t b = 0, g = 0, r = 0;
      for (int y = y0; y < y1; ++y) {
        const uint32_t* row = src + size_t(y) * size_t(src_stride);
        for (int x = x0; x < x1; ++x) {
          const uint32_t p = row[x];
          b += p & 0xFF;
          g += (p >> 8) & 0xFF;
          r += (p >> 16) & 0xFF;
        }
      }
      const uint32_t n = uint32_t((y1 - y0) * (x1 - x0)), h = n / 2;
      dst[size_t(dy) * size_t(d.w) + size_t(dx)] =
          0xFF000000u | (((r + h) / n) << 16) | (((g + h) / n) << 8) | ((b + h) / n);
    }
  }
}

}  // namespace javil
