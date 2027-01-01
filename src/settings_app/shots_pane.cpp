#include "settings_app/shots_pane.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include "clips/clip_delete.h"
#include "shot/shot_output.h"
#include "shot/shot_read.h"

namespace javil {

using namespace panel;

namespace {

constexpr UINT kMsgScan = ShotsPane::kFirstMsg, kMsgSmall = kMsgScan + 1, kMsgLarge = kMsgScan + 2, kMsgGif = kMsgScan + 3;
static_assert(kMsgGif == ShotsPane::kLastMsg);
constexpr UINT_PTR kLookTimer = ShotsPane::kFirstTimer, kSureTimer = kLookTimer + 1;
static_assert(kSureTimer == ShotsPane::kLastTimer);
constexpr UINT kLookMs = 2000, kSureMs = 3000;
constexpr ULONGLONG kDoubleClickMs = 400;
constexpr int kCellW = 136, kCellH = 78;

bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

HRESULT read_entry(const std::wstring& path, Size fit, ClipPictures::Entry& out) {
  Size size{};
  const HRESULT hr = read_shot(path, fit, size, out.picture);
  if (FAILED(hr)) out.picture = {};
  else out.facts.w = size.w, out.facts.h = size.h;
  return hr;
}

}  // namespace

struct ShotsPane::Scan {
  HWND hwnd;
  std::wstring dir;
  std::vector<ClipFile> before, found;
  std::atomic<bool> done{false};
};

struct ShotsPane::Gif {
  HWND hwnd;
  std::wstring path;
  std::mutex mu;
  std::condition_variable wake;
  bool stop = false;
  std::shared_ptr<const ClipFrame> now;

  void run() {
    GifFrames frames;
    if (FAILED(frames.open(path)) || frames.count() < 2) return;
    auto due = std::chrono::steady_clock::now();
    for (;;) {
      auto f = std::make_shared<ClipFrame>();
      int ms = 0;
      if (FAILED(frames.next(*f, ms))) return;
      std::unique_lock lock(mu);
      if (wake.wait_until(lock, due, [&] { return stop; })) return;
      while (IsIconic(hwnd))
        if (wake.wait_for(lock, std::chrono::milliseconds(200), [&] { return stop; })) return;
      now = std::move(f);
      PostMessageW(hwnd, kMsgGif, 0, 0);
      due = std::max(due, std::chrono::steady_clock::now() - std::chrono::milliseconds(200)) + std::chrono::milliseconds(ms);
    }
  }
};

ShotsPane::~ShotsPane() { stop(); }

void ShotsPane::start(HWND hwnd, float scale, const std::wstring& dir) {
  hwnd_ = hwnd;
  scale_ = scale;
  dir_ = dir;
  small_ = std::make_unique<ClipPictures>(hwnd, kMsgSmall, read_entry);
  large_ = std::make_unique<ClipPictures>(hwnd, kMsgLarge, read_entry, 4);
  SetTimer(hwnd, kLookTimer, kLookMs, nullptr);
  look();
}

void ShotsPane::stop() {
  if (!hwnd_) return;
  for (UINT_PTR t = kFirstTimer; t <= kLastTimer; ++t) KillTimer(hwnd_, t);
  stop_gif();
  scan_.reset();
  large_.reset();
  small_.reset();
  hwnd_ = nullptr;
}

void ShotsPane::set_dir(const std::wstring& dir) {
  if (dir == dir_) return;
  dir_ = dir;
  scan_.reset();
  v_.shots.files.clear();
  v_.shots.scanned = false;
  v_.shots.at = {};
  changed();
  look();
}

void ShotsPane::set_scale(float scale) {
  scale_ = scale;
  changed();
}

Size ShotsPane::px(int w, int h) const {
  return {int(std::lround(double(w) * double(scale_))), int(std::lround(double(h) * double(scale_)))};
}

void ShotsPane::look() {
  if (scan_ || !here()) return;
  scan_ = std::make_shared<Scan>();
  scan_->hwnd = hwnd_;
  scan_->dir = dir_;
  scan_->before = v_.shots.files;
  std::thread([s = scan_] {
    s->found = scan_shots(s->dir, s->before);
    s->done = true;
    PostMessageW(s->hwnd, kMsgScan, 0, 0);
  }).detach();
}

void ShotsPane::on_scan() {
  if (!scan_ || !scan_->done) return;
  std::vector<ClipFile> found = std::move(scan_->found);
  scan_.reset();
  ShotsView& c = v_.shots;
  const bool first = !std::exchange(c.scanned, true);
  const WORD day = c.now.wDay;
  GetLocalTime(&c.now);
  if (found == c.files) {
    if (first || day != c.now.wDay) changed();
    return;
  }
  c.at = keep_shots(c.at, c.files, found);
  c.files = std::move(found);
  forget_question();
  if (v_.shown.shot) {
    const auto it = std::find_if(c.files.begin(), c.files.end(), [&](const ClipFile& f) { return f.path == c.open.path; });
    if (it == c.files.end()) {
      close();
      say(L"PICTURE NOT FOUND");
    } else {
      c.open = *it;
    }
  }
  changed();
}

void ShotsPane::changed() {
  if (v_.page != Page::Shots) return;
  show_shots(v_);
  if (!hwnd_) return;
  ShotsView& c = v_.shots;
  std::vector<ClipFile> want;
  if (v_.shown.shot) {
    want.push_back(c.open);
    for (int d : {1, -1})
      if (const size_t i = size_t(c.at.sel + d); i < c.members.size()) want.push_back(c.files[c.members[i]]);
    large_->want(want, px(v_.layout.shot.w(), v_.layout.shot.h()));
  } else {
    for (int i = 0; i < kGridCells + kGridCols; ++i)
      if (const ClipFile* f = grid_shot(v_, i)) want.push_back(*f);
    small_->want(want, px(kCellW, kCellH));
  }
  take_pictures();
}

void ShotsPane::take_pictures() {
  ShotsView& c = v_.shots;
  for (int i = 0; i < kGridCells; ++i) {
    const ClipFile* f = grid_shot(v_, i);
    c.cell[size_t(i)] = f ? small_->get(*f) : nullptr;
  }
  if (v_.shown.shot) c.large = large_->get(c.open);
  redraw();
}

void ShotsPane::on_message(UINT msg) {
  if (!hwnd_) return;
  if (msg == kMsgScan) {
    on_scan();
  } else if (msg == kMsgGif) {
    if (!gif_) return;
    std::lock_guard lock(gif_->mu);
    v_.shots.playing = gif_->now;
    redraw();
  } else if (here()) {
    take_pictures();
  }
}

void ShotsPane::on_timer(UINT_PTR id) {
  if (!hwnd_) return;
  if (id == kLookTimer) {
    if (!IsIconic(hwnd_)) look();
  } else {
    forget_question();
  }
}

void ShotsPane::open(const ClipFile& f) {
  const ClipFile file = f;
  forget_question();
  stop_gif();
  v_.shown.shot = true;
  v_.shots.open = file;
  v_.shots.large.reset();
  play();
  changed();
}

void ShotsPane::play() {
  if (!is_gif(v_.shots.open)) return;
  gif_ = std::make_shared<Gif>();
  gif_->hwnd = hwnd_;
  gif_->path = v_.shots.open.path;
  std::thread([g = gif_] {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    g->run();
    if (SUCCEEDED(com)) CoUninitialize();
  }).detach();
}

void ShotsPane::stop_gif() {
  if (gif_) {
    std::lock_guard lock(gif_->mu);
    gif_->stop = true;
    gif_->wake.notify_all();
  }
  gif_.reset();
  v_.shots.playing.reset();
}

void ShotsPane::leave() {
  if (!hwnd_) return;
  forget_question();
  stop_gif();
  v_.shown.shot = false;
  v_.shots.open = {};
  v_.shots.large.reset();
}

void ShotsPane::close() {
  if (!v_.shown.shot) return;
  leave();
  v_.focus = kCtlShotGrid;
  v_.hover = {};
  changed();
}

void ShotsPane::move(int delta) {
  ShotsView& c = v_.shots;
  const ShotPlace was = c.at;
  c.at = move_shot(c.at, c.files, delta);
  if (c.at == was) return;
  if (v_.shown.shot) return open(c.files[c.members[size_t(c.at.sel)]]);
  forget_question();
  changed();
}

void ShotsPane::pick_group(int group) {
  const ShotGroup g = ShotGroup(std::clamp(group, 0, 2));
  if (g == v_.shots.at.group) return;
  v_.shots.at = {g, 0, 0};
  forget_question();
  changed();
}

void ShotsPane::ask(bool by_key) {
  forget_question();
  v_.shots.sure = true;
  asked_by_key_ = by_key;
  asked_ = GetTickCount64();
  SetTimer(hwnd_, kSureTimer, kSureMs, nullptr);
  redraw();
}

bool ShotsPane::answered() const { return GetTickCount64() - asked_ >= kDoubleClickMs; }

void ShotsPane::forget_question() {
  if (!v_.shots.sure && v_.shots.warning.empty()) return;
  v_.shots.sure = false;
  v_.shots.warning.clear();
  KillTimer(hwnd_, kSureTimer);
  redraw();
}

void ShotsPane::say(const wchar_t* text) {
  forget_question();
  v_.shots.warning = text;
  SetTimer(hwnd_, kSureTimer, kSureMs, nullptr);
  redraw();
}

void ShotsPane::mouse_on(int ctl) {
  if (ctl != kCtlShotDelete && ctl != kCtlShotCellDelete) forget_question();
}

void ShotsPane::hover(CtlRef t) {
  const int cell = t.ctl == kCtlShotGrid || t.ctl == kCtlShotCellDelete ? t.sub : -1;
  const bool on_asked = t.ctl == kCtlShotDelete || (cell >= 0 && cell == v_.shots.at.sel - v_.shots.at.top * kGridCols);
  if (v_.shots.sure && !asked_by_key_ && !on_asked) forget_question();
}

void ShotsPane::remove(const ClipFile& f) {
  if (deleting_) return;
  deleting_ = true;
  const ClipFile file = f;
  forget_question();
  const bool found = there(file.path);
  const Deleted d = found ? recycle_clip(file.path, hwnd_) : Deleted::Failed;
  deleting_ = false;
  if (!hwnd_) return;  // closed while Windows asked
  ShotsView& c = v_.shots;
  if (found && d != Deleted::Yes) return say(d == Deleted::NoBin ? L"THIS DRIVE HAS NO RECYCLE BIN" : L"COULD NOT DELETE THIS PICTURE");
  scan_.reset();  // one that began before the delete would bring it back
  std::vector<ClipFile> left = c.files;
  std::erase_if(left, [&](const ClipFile& x) { return x.path == file.path; });
  c.at = keep_shots(c.at, c.files, left);
  c.files = std::move(left);
  close();
  if (!found) say(L"PICTURE NOT FOUND");
  changed();
}

void ShotsPane::press(CtlRef t, bool mouse) {
  ShotsView& c = v_.shots;
  switch (t.ctl) {
    case kCtlShotGroup:
      if (mouse) pick_group(t.sub);
      return;
    case kCtlShotGrid:
      if (mouse) c.at.sel = c.at.top * kGridCols + t.sub;
      if (const ClipFile* f = chosen()) {
        v_.focus = kCtlShotCopy;
        open(*f);
      }
      return;
    case kCtlShotCellDelete: {
      const int i = c.at.top * kGridCols + t.sub;
      const ClipFile* f = grid_shot(v_, t.sub);
      if (!f) return;
      if (c.sure && !asked_by_key_ && i == c.at.sel) {
        if (answered()) remove(*f);
        return;
      }
      c.at.sel = i;
      return ask(false);
    }
    case kCtlShotsFolder: {
      const std::wstring own = shots_dir(dir_);
      const bool has = there(own);
      if (!has) SHCreateDirectoryExW(nullptr, dir_.c_str(), nullptr);
      ShellExecuteW(hwnd_, L"open", (has ? own : dir_).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      return;
    }
    case kCtlShotCopy: {
      const HCURSOR was = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
      const bool ok = copy_shot_file(hwnd_, c.open.path, is_gif(c.open));
      SetCursor(was);
      return say(ok ? L"COPIED" : there(c.open.path) ? L"COULD NOT COPY THIS PICTURE" : L"PICTURE NOT FOUND");
    }
    case kCtlShotFolder:
      if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(c.open.path.c_str())) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        ILFree(id);
      } else {
        say(L"PICTURE NOT FOUND");
      }
      return;
    case kCtlShotDelete:
      if (!c.sure) ask(!mouse);
      else if (answered()) remove(c.open);
      return;
    case kCtlShotClose: return close();
    default: return;
  }
}

bool ShotsPane::on_key(UINT vk, bool by_mouse, bool again) {
  if (!here()) return false;
  ShotsView& c = v_.shots;
  const bool pressed = vk == VK_SPACE || vk == VK_RETURN;
  if (vk != VK_DELETE && !(pressed && v_.focus == kCtlShotDelete)) forget_question();
  const int along = vk == VK_RIGHT ? 1 : vk == VK_LEFT ? -1 : 0;
  const int down = vk == VK_DOWN ? 1 : vk == VK_UP ? -1 : 0;
  if (vk == VK_DELETE) {
    if (again) return true;
    const ClipFile* f = v_.shown.shot ? &c.open : chosen();
    if (!v_.shown.shot) {
      if (v_.shown.shots == 0) return true;
      v_.focus = kCtlShotGrid;
      if (!f) {  // scrolled away: SURE? must show on it first
        c.at = move_shot(c.at, c.files, 0);
        changed();
      }
    }
    if (!c.sure || !f) ask(true);
    else if (answered()) remove(*f);
    return true;
  }
  const bool elsewhere = !by_mouse && (v_.focus == kCtlPage || v_.focus == kCtlTheme);
  if (v_.shown.shot) {
    if (along && !elsewhere) {
      move(along);
      return true;
    }
    return pressed && again;  // a held key presses a button once
  }
  if (v_.focus == kCtlShotGroup && down) {
    pick_group(int(c.at.group) + down);
    return true;
  }
  if (v_.shown.shots == 0 || !(v_.focus == kCtlShotGrid || (by_mouse && v_.focus != kCtlShotGroup))) return false;
  if (along || down) {
    v_.focus = kCtlShotGrid;
    move(along + down * kGridCols);
    return true;
  }
  if (vk == VK_RETURN && v_.focus == kCtlPage) v_.focus = kCtlShotGrid;  // the tab was clicked: the chosen one opens
  return false;
}

bool ShotsPane::scrolls(int x, int y, const Metrics& m) const {
  if (v_.page != Page::Shots) return false;
  const RectI r = m.at(v_.shown.shot ? v_.layout.shot : v_.layout.grid);
  return x >= r.l && x < r.r && y >= r.t && y < r.b && (v_.shown.shot || int(v_.shots.members.size()) > kGridCells);
}

void ShotsPane::scroll(int notches) {
  if (v_.shown.shot) return move(notches > 0 ? -1 : 1);
  ShotPlace at = v_.shots.at;
  at.top -= notches;
  at = clamp_shots(at, v_.shots.files);
  if (at == v_.shots.at) return;
  v_.shots.at = at;
  forget_question();
  changed();
}

}  // namespace javil
