#include "core/picture_times.h"

#include <algorithm>
#include <cstdlib>

namespace javil {

void PictureTimes::start(int fps) {
  std::lock_guard lock(mu_);
  fps_ = fps;
  ticks_.clear();
  last_ = -1;
  at_ = 0;
  agreed_ = true;
}

void PictureTimes::wrote(int64_t tick) {
  std::lock_guard lock(mu_);
  ticks_.push_back(tick);
}

int64_t PictureTimes::begins(int64_t tick, uint32_t timescale) const {
  const int64_t fps = std::max(fps_, 1);
  return (2 * tick * int64_t(timescale) + fps) / (2 * fps);
}

bool PictureTimes::agrees(const std::vector<uint32_t>& sink, uint32_t timescale) {
  std::lock_guard lock(mu_);
  if (sink.size() > ticks_.size()) agreed_ = false;
  const int64_t slack = begins(1, timescale) / 2;  // the sink rounds its own way, never by half a picture
  for (size_t i = 0; agreed_ && i + 1 < sink.size(); ++i) {
    const int64_t length = begins(ticks_[i + 1], timescale) - begins(ticks_[i], timescale);
    agreed_ = std::abs(length - int64_t(sink[i])) <= slack;
  }
  return agreed_;
}

std::vector<uint32_t> PictureTimes::durations(size_t count, uint32_t timescale) {
  std::lock_guard lock(mu_);
  std::vector<uint32_t> out;
  out.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    ++last_;  // without a tick of its own it comes right after the one before
    if (!ticks_.empty()) {
      last_ = ticks_.front();
      ticks_.pop_front();
    }
    const int64_t end = begins(ticks_.empty() ? last_ + 1 : ticks_.front(), timescale);
    out.push_back(uint32_t(std::clamp<int64_t>(end - at_, 1, UINT32_MAX)));
    at_ += out.back();
  }
  return out;
}

}  // namespace javil
