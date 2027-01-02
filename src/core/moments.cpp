#include "core/moments.h"

#include <algorithm>

#include "core/own_box.h"

namespace javil {
namespace {

constexpr BoxId kId{'j', 'a', 'v', 'i', 'l', '-', 'm', 'o', 'm', 'e', 'n', 't', 's', '-', '0', '1'};
constexpr uint8_t kVersion = 1;
constexpr size_t kVersionAt = kOwnBoxHead, kCountAt = kVersionAt + 1, kTimesAt = kCountAt + 2;
constexpr int64_t kNearMs = 100;     // the picture shown for a moment began up to this long before it
constexpr int64_t kShownMs = 500;    // how long a moment is the current one while the clip plays on
constexpr int64_t kPlayedOnMs = 1000;

}  // namespace

std::vector<uint8_t> moments_box(std::vector<int64_t> ms) {
  std::erase_if(ms, [](int64_t t) { return t < 0 || t > int64_t(UINT32_MAX); });
  std::sort(ms.begin(), ms.end());
  ms.erase(std::unique(ms.begin(), ms.end()), ms.end());
  if (ms.size() > kMostMoments) ms.erase(ms.begin(), ms.end() - ptrdiff_t(kMostMoments));
  if (ms.empty()) return {};
  std::vector<uint8_t> b = begin_own_box(kId);
  b.push_back(kVersion);
  b.push_back(uint8_t(ms.size() >> 8));
  b.push_back(uint8_t(ms.size()));
  for (int64_t t : ms)
    for (int shift : {24, 16, 8, 0}) b.push_back(uint8_t(t >> shift));
  end_own_box(b);
  return b;
}

std::vector<int64_t> parse_moments(const uint8_t* box, size_t n) {
  if (!is_own_box(box, n, kId) || n < kTimesAt || box[kVersionAt] != kVersion) return {};
  const size_t count = size_t(box[kCountAt]) << 8 | box[kCountAt + 1];
  if (n != kTimesAt + 4 * count) return {};
  std::vector<int64_t> ms;
  for (size_t i = 0; i < count; ++i) {
    int64_t t = 0;
    for (size_t k = 0; k < 4; ++k) t = t << 8 | box[kTimesAt + 4 * i + k];
    ms.push_back(t);
  }
  std::sort(ms.begin(), ms.end());
  return ms;
}

bool append_moments(const std::wstring& path, const std::vector<int64_t>& ms) {
  const std::vector<uint8_t> box = moments_box(ms);
  return box.empty() || append_own_box(path, box);
}

std::vector<int64_t> read_moments(const std::wstring& path) {
  std::vector<int64_t> ms;
  const bool whole = read_own_boxes(path, kTimesAt + 4 * kMostMoments, [&](const std::vector<uint8_t>& b) {
    if (std::vector<int64_t> found = parse_moments(b.data(), b.size()); !found.empty()) ms = std::move(found);
  });
  return whole ? ms : std::vector<int64_t>{};
}

std::vector<int64_t> moments_within(const std::vector<int64_t>& ms, int64_t from, int64_t to, int64_t grace) {
  std::vector<int64_t> in;
  if (to <= from) return in;
  for (int64_t t : ms) {
    if (t < from || (t >= to && t - to >= grace)) continue;
    const int64_t at = std::min(t, to - 1) - from;
    if (in.empty() || in.back() != at) in.push_back(at);
  }
  return in;
}

std::optional<int64_t> step_moment(const std::vector<int64_t>& ms, int64_t from, int64_t to, int64_t at, int dir, bool playing) {
  std::optional<int64_t> back;
  const int64_t near_by = playing ? kPlayedOnMs : kNearMs;
  for (int64_t t : ms) {
    if (t < from || t > to) continue;
    if (dir > 0 && t > at + kNearMs) return t;
    if (dir < 0 && t < at - near_by) back = t;
  }
  return back;
}

int moment_at(const std::vector<int64_t>& ms, int64_t at) {
  int found = -1;
  for (size_t i = 0; i < ms.size() && ms[i] - kNearMs <= at; ++i)
    if (at <= ms[i] + kShownMs) found = int(i);
  return found;
}

}  // namespace javil
