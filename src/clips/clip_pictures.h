#pragma once
// The facts and a still picture of each clip (or screenshot) on screen, read on a thread of its own and kept in memory only.
#include <windows.h>

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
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

  using Reader = HRESULT (*)(const std::wstring& path, Size fit, Entry& out);
  // Posts `msg` to `hwnd` whenever one has been read. `reader`: for other files than clips. `most`: pictures kept.
  ClipPictures(HWND hwnd, UINT msg, Reader reader = nullptr, size_t most = 96);  // 96: six screens of the grid
  ~ClipPictures();                    // waits half a second at most for the clip being read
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
  struct Shared {
    HWND hwnd;
    UINT msg;
    Reader reader;
    size_t most;
    std::mutex mu;
    std::condition_variable wake;
    std::vector<Key> queue;  // the most wanted last
    Size fit{};
    uint64_t turn = 0;
    std::map<Key, Kept> kept;
    bool quit = false, done = false;
  };
  static void run(Shared& s);

  const std::shared_ptr<Shared> s_;
};

}  // namespace javil
