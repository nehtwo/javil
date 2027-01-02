#pragma once
// A clip's sound tracks side by side, as unbroken runs: what the player mixes and what is saved come from here.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "clips/clip_reader.h"

namespace javil {

inline int64_t frames_of(int64_t hns) { return (hns * kClipRate + kHns / 2) / kHns; }

// The clip's sound tracks from one place on, each as an unbroken run of frames.
class ClipTracks {
 public:
  explicit ClipTracks(ClipSource& s) : source_(s), runs_(s.sounds()) {}

  HRESULT start(int64_t at_hns) {
    next_ = frames_of(at_hns);
    for (Run& r : runs_) r = {};
    return source_.seek(at_hns);
  }
  int64_t at() const { return next_; }
  // `frames` more of every track, silent where it has nothing. The pointers hold until the next call.
  HRESULT take(size_t frames, std::vector<const float*>& out) {
    out.clear();
    for (size_t k = 0; k < runs_.size(); ++k) {
      Run& r = runs_[k];
      r.sound.erase(r.sound.begin(), r.sound.begin() + ptrdiff_t(std::min(r.used, r.sound.size())));
      r.used = frames * 2;
      while (!r.ended && r.sound.size() < frames * 2) {
        piece_.clear();
        int64_t t = 0;
        const HRESULT hr = source_.next_sound(k, piece_, t);
        if (FAILED(hr)) return hr;
        if (hr == S_FALSE) {
          r.ended = true;
          break;
        }
        // Pieces follow each other; only the first one's place, or a real gap, counts. A session has gaps of up to a block,
        // 21 ms, where it was cut.
        const int64_t have = next_ + int64_t(r.sound.size() / 2);
        int64_t from = frames_of(t);
        if (r.begun && std::abs(from - r.expected) < kClipRate / 400) from = r.expected;
        r.begun = true;
        r.expected = from + int64_t(piece_.size() / 2);
        if (from > have) r.sound.resize(r.sound.size() + size_t(std::min<int64_t>(from - have, kClipRate * 10)) * 2);
        const size_t skip = size_t(std::clamp<int64_t>(have - from, 0, int64_t(piece_.size() / 2))) * 2;
        r.sound.insert(r.sound.end(), piece_.begin() + ptrdiff_t(skip), piece_.end());
      }
      if (r.sound.size() < frames * 2) r.sound.resize(frames * 2);
    }
    for (const Run& r : runs_) out.push_back(r.sound.data());
    next_ += int64_t(frames);
    return S_OK;
  }

 private:
  struct Run {
    std::vector<float> sound;  // from next_ on, once the `used` samples of the last call are gone
    size_t used = 0;
    int64_t expected = 0;
    bool begun = false, ended = false;
  };
  ClipSource& source_;
  std::vector<Run> runs_;
  std::vector<float> piece_;
  int64_t next_ = 0;  // the next frame to give
};

}  // namespace javil
