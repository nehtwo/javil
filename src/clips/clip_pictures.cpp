#include "clips/clip_pictures.h"

#include <algorithm>

namespace javil {
namespace {

constexpr size_t kKept = 96;           // six screens of the grid
constexpr int64_t kPictureAtMs = 1000;  // past a fade or a black first picture

}  // namespace

ClipPictures::ClipPictures(HWND hwnd, UINT msg) : hwnd_(hwnd), msg_(msg), thread_([this] { run(); }) {}

ClipPictures::~ClipPictures() {
  {
    std::lock_guard lock(mu_);
    quit_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

void ClipPictures::want(const std::vector<ClipFile>& clips, Size fit) {
  {
    std::lock_guard lock(mu_);
    ++turn_;
    fit_ = fit;
    queue_.clear();
    for (const ClipFile& c : clips) {
      const auto have = kept_.find(key_of(c));
      if (have != kept_.end()) have->second.used = turn_;
      if (have == kept_.end() || have->second.fit.w != fit.w || have->second.fit.h != fit.h) queue_.push_back(key_of(c));
    }
    std::reverse(queue_.begin(), queue_.end());
  }
  wake_.notify_all();
}

std::shared_ptr<const ClipPictures::Entry> ClipPictures::get(const ClipFile& c) const {
  std::lock_guard lock(mu_);
  const auto have = kept_.find(key_of(c));
  return have == kept_.end() ? nullptr : have->second.entry;
}

void ClipPictures::run() {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    ClipDevice device;
    bool tried = false;
    std::unique_lock lock(mu_);
    for (;;) {
      wake_.wait(lock, [this] { return quit_ || !queue_.empty(); });
      if (quit_) break;
      const Key key = queue_.back();
      queue_.pop_back();
      const Size fit = fit_;
      const uint64_t turn = turn_;
      lock.unlock();

      if (!tried) make_clip_device(device);  // without one the processor does it
      tried = true;
      auto e = std::make_shared<Entry>();
      e->hr = read_facts(key.path, e->facts);
      if (SUCCEEDED(e->hr) && e->facts.w) {
        const int64_t at = std::min(kPictureAtMs, e->facts.ms / 2);
        e->hr = read_picture(key.path, at, device, fit, e->picture);
        if (FAILED(e->hr)) e->picture = {};
      }

      lock.lock();
      kept_[key] = {std::move(e), fit, turn};
      while (kept_.size() > kKept)
        kept_.erase(std::min_element(kept_.begin(), kept_.end(),
                                     [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
      if (!quit_) PostMessageW(hwnd_, msg_, 0, 0);
    }
  }
  if (SUCCEEDED(com)) CoUninitialize();
}

}  // namespace javil
