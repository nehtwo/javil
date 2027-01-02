#pragma once
// When each picture of a replay was taken. Pictures are left out when the PC is too busy, and the fragmented MP4 sink
// forgets the length of such a gap when it falls between two fragments; the lengths are put right from here.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace javil {

class PictureTimes {  // thread-safe: the pacer writes, the sink's thread reads
 public:
  void start(int fps);       // the encoder opened (again): forgets everything
  void wrote(int64_t tick);  // right before WriteSample; the picture is shown from tick / fps
  // The sink's own lengths of the next pictures, all but the last, are what the ticks say. False once: false from then
  // on, since an encoder that drops or adds pictures itself cannot be counted along with.
  bool agrees(const std::vector<uint32_t>& sink, uint32_t timescale);
  // Of the next `count` pictures in the stream, which are then done with. Each lasts until the next one; when that is
  // not known yet, one tick, and the time that is missing goes on the picture after it.
  std::vector<uint32_t> durations(size_t count, uint32_t timescale);

 private:
  int64_t begins(int64_t tick, uint32_t timescale) const;

  std::mutex mu_;
  int fps_ = 0;
  std::deque<int64_t> ticks_;  // of the pictures not in the stream yet
  int64_t last_ = -1;          // the newest picture's tick in the stream
  int64_t at_ = 0;             // the stream's end so far, in the track's units
  bool agreed_ = true;
};

}  // namespace javil
