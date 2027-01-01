#pragma once
// The facts and a still picture of each clip on screen, read on a thread of its own and kept in memory only.
#include <windows.h>

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "clips/clip_reader.h"
#include "core/clip_list.h"

namespace javil {

class ClipPictures {
 public:
  struct Entry {
    ClipFacts facts;
    ClipFrame picture;  // empty when `hr` is a failure, and for a clip without a picture
    HRESULT hr = S_OK;
  };

  ClipPictures(HWND hwnd, UINT msg);  // posts `msg` to `hwnd` whenever a clip has been read
  ~ClipPictures();                    // waits for the clip being read
  ClipPictures(const ClipPictures&) = delete;
  ClipPictures& operator=(const ClipPictures&) = delete;

  // What to read, most wanted first, scaled to fit inside `fit`. It replaces what was asked for before.
  void want(const std::vector<ClipFile>& clips, Size fit);
  std::shared_ptr<const Entry> get(const ClipFile& c) const;  // null: not read yet

 private:
  struct Key {
    std::wstring path;
    uint64_t bytes, written;
    auto operator<=>(const Key&) const = default;
  };
  struct Kept {
    std::shared_ptr<const Entry> entry;
    Size fit;
    uint64_t used;  // the want() that last asked for it
  };
  static Key key_of(const ClipFile& c) { return {c.path, c.bytes, c.written}; }
  void run();

  const HWND hwnd_;
  const UINT msg_;
  mutable std::mutex mu_;
  std::condition_variable wake_;
  std::vector<Key> queue_;  // the most wanted last
  Size fit_{};
  uint64_t turn_ = 0;
  std::map<Key, Kept> kept_;
  bool quit_ = false;
  std::thread thread_;
};

}  // namespace javil
