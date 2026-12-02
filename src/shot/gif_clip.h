#pragma once
// The frames of a GIF recording, kept in memory compressed (Windows' XPRESS, cabinet.dll, delay-loaded). A frame
// that is identical to the one before it shares that frame's data, so a still screen costs almost nothing.
#include <windows.h>

#include <cstdint>
#include <mutex>
#include <vector>

#include "core/resolution.h"

namespace javil {

class GifClip {
 public:
  GifClip() = default;
  ~GifClip();
  GifClip(const GifClip&) = delete;
  GifClip& operator=(const GifClip&) = delete;

  // Empties the clip; every frame will be `size` (top-down BGRA).
  void reset(Size size);
  Size size() const { return size_; }
  // Adds a frame (size().w x size().h px). False, and nothing added, once the compressed frames would pass
  // kGifMemoryBudget or kGifMaxFrames are stored, or compression fails.
  bool add(const std::vector<uint32_t>& px);
  int count() const;
  // Frame i, decompressed. False if i is out of range or decompression fails.
  bool frame(int i, std::vector<uint32_t>& out) const;
  // Frames a and b hold the same pixels (one was stored as a repeat of the other).
  bool same(int a, int b) const;
  size_t bytes() const;

 private:
  Size size_{0, 0};
  mutable std::mutex mu_;
  std::vector<std::vector<uint8_t>> blobs_;  // distinct frames, compressed
  std::vector<int> index_;                   // frame -> blob
  std::vector<uint32_t> last_;               // the last added frame, to spot repeats
  size_t bytes_ = 0;
  void* compressor_ = nullptr;
  mutable void* decompressor_ = nullptr;
};

}  // namespace javil
