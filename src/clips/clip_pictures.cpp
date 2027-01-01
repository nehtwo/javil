#include "clips/clip_pictures.h"

#include <algorithm>
#include <chrono>
#include <thread>

namespace javil {
namespace {

constexpr int64_t kPictureAtMs = 1000;  // past a fade or a black first picture

}  // namespace

ClipPictures::ClipPictures(HWND hwnd, UINT msg, Reader reader, size_t most) : s_(std::make_shared<Shared>()) {
  s_->hwnd = hwnd;
  s_->msg = msg;
  s_->reader = reader;
  s_->most = most;
  std::thread([s = s_] {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    run(*s);
    if (SUCCEEDED(com)) CoUninitialize();
    {
      std::lock_guard lock(s->mu);
      s->done = true;
    }
    s->wake.notify_all();
  }).detach();
}

ClipPictures::~ClipPictures() {
  std::unique_lock lock(s_->mu);
  s_->quit = true;
  s_->wake.notify_all();
  s_->wake.wait_for(lock, std::chrono::milliseconds(500), [this] { return s_->done; });
}

void ClipPictures::want(const std::vector<ClipFile>& clips, Size fit) {
  {
    std::lock_guard lock(s_->mu);
    ++s_->turn;
    s_->fit = fit;
    s_->queue.clear();
    for (const ClipFile& c : clips) {
      const auto have = s_->kept.find(key_of(c));
      if (have != s_->kept.end()) have->second.used = s_->turn;
      if (have == s_->kept.end() || !(have->second.fit == fit)) s_->queue.push_back(key_of(c));
    }
    std::reverse(s_->queue.begin(), s_->queue.end());
  }
  s_->wake.notify_all();
}

std::shared_ptr<const ClipPictures::Entry> ClipPictures::get(const ClipFile& c) const {
  std::lock_guard lock(s_->mu);
  const auto have = s_->kept.find(key_of(c));
  return have == s_->kept.end() ? nullptr : have->second.entry;
}

void ClipPictures::run(Shared& s) {
  ClipDevice device;
  bool tried = false;
  std::unique_lock lock(s.mu);
  for (;;) {
    s.wake.wait(lock, [&] { return s.quit || !s.queue.empty(); });
    if (s.quit) return;
    const Key key = s.queue.back();
    s.queue.pop_back();
    const Size fit = s.fit;
    const uint64_t turn = s.turn;
    const auto have = s.kept.find(key);  // wanted again while it was being read
    if (have != s.kept.end() && have->second.fit == fit) continue;
    lock.unlock();

    if (!s.reader && (!tried || (device.d3d && FAILED(device.d3d->GetDeviceRemovedReason()))))
      make_clip_device(device);  // without one the processor does it
    tried = true;
    auto e = std::make_shared<Entry>();
    e->hr = s.reader ? s.reader(key.path, fit, *e) : read_facts(key.path, e->facts);
    if (!s.reader && SUCCEEDED(e->hr) && e->facts.w) {
      const int64_t at = std::min(kPictureAtMs, e->facts.ms / 2);
      e->hr = read_picture(key.path, at, device, fit, e->picture);
      if (FAILED(e->hr)) e->picture = {};
    }

    lock.lock();
    s.kept[key] = {std::move(e), fit, turn};
    while (s.kept.size() > s.most)
      s.kept.erase(std::min_element(s.kept.begin(), s.kept.end(),
                                    [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
    if (!s.quit) PostMessageW(s.hwnd, s.msg, 0, 0);
  }
}

}  // namespace javil
