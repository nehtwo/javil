#pragma once
// Plays a clip: one thread reads and shows its pictures, one plays its sound. The sound sets the pace, or the clock when
// there is none, and the pictures follow it.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "clips/clip_reader.h"

namespace javil {

// For javil_clip_probe.
struct ClipPlayerTest {
  bool mute = false;                     // plays at volume 0
  std::atomic<bool> lose_speaker{false};  // once, as if it had been unplugged
  std::atomic<bool> other_speaker{false};  // once, as if Windows had been given another default one
  std::function<void(const float* sound, size_t frames, int64_t at_frame)> mixed;  // what goes to the speaker
  std::function<void(const ClipFrame& f, int64_t clock_hns)> shown;
};

class ClipPlayer {
 public:
  enum class State { Closed, Opening, Playing, Paused, Ended, Failed };

  // Posts `msg` to `hwnd` for a new picture, a changed state and a moved position; again only after latest().
  ClipPlayer(HWND hwnd, UINT msg, std::shared_ptr<ClipPlayerTest> test = nullptr);
  ~ClipPlayer();
  ClipPlayer(const ClipPlayer&) = delete;
  ClipPlayer& operator=(const ClipPlayer&) = delete;

  // Starts playing. `shown`: the largest picture wanted, in pixels.
  void open(const std::wstring& path, Size shown, bool sound, bool loop);
  // Silent at once. With `wait` the file is free when it returns, unless a thread is stuck for over half a second.
  void close(bool wait);

  void play(bool on);  // at the end: from the start (of the range)
  void seek(int64_t ms);
  // Plays only this part, in ms; to 0: to the end. Every other place is moved into it.
  void set_range(int64_t from, int64_t to);
  void step(int frames);  // pauses; one picture on (1) or back (-1)
  void set_tracks(const std::vector<bool>& on);
  void resize(Size shown);

  State state() const;
  int64_t position_ms() const;
  std::shared_ptr<const ClipFrame> latest() const;  // null: none yet

 private:
  struct Shared;
  struct Card;  // the graphics card, kept from clip to clip
  const HWND hwnd_;
  const UINT msg_;
  const std::shared_ptr<ClipPlayerTest> test_;
  std::shared_ptr<Card> card_;
  std::shared_ptr<Shared> now_;  // null: closed
};

// By sound track: nothing in it is louder than -60 dB. Reads the whole clip; empty when `stop` is set or it cannot be read.
std::vector<bool> quiet_tracks(const std::wstring& path, const std::atomic<bool>& stop);

}  // namespace javil
