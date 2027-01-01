#include "settings_app/clips_pane.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <thread>
#include <utility>

#include "clips/clip_delete.h"

namespace javil {

using namespace panel;

namespace {

constexpr UINT kMsgScan = ClipsPane::kFirstMsg, kMsgPicture = kMsgScan + 1, kMsgPlayer = kMsgScan + 2,
               kMsgPreview = kMsgScan + 3, kMsgQuiet = kMsgScan + 4;
static_assert(kMsgQuiet == ClipsPane::kLastMsg);
constexpr UINT_PTR kLookTimer = ClipsPane::kFirstTimer, kHoverTimer = kLookTimer + 1, kSureTimer = kLookTimer + 2,
                   kGoneTimer = kLookTimer + 3;
static_assert(kGoneTimer == ClipsPane::kLastTimer);
constexpr UINT kLookMs = 2000, kHoverMs = 300, kSureMs = 3000, kGoneMs = 2000;
constexpr ULONGLONG kDoubleClickMs = 400;
constexpr int kCellW = 136, kCellH = 78;  // a picture in the grid; RECENT CLIPS shrinks the same one

bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool inside(RectI r, int x, int y) { return x >= r.l && x < r.r && y >= r.t && y < r.b; }

}  // namespace

struct ClipsPane::Scan {
  HWND hwnd;
  std::wstring dir;
  std::vector<ClipFile> before, found;
  std::atomic<bool> done{false};
};

struct ClipsPane::Quiet {
  HWND hwnd;
  std::wstring path;
  std::vector<bool> silent;
  std::atomic<bool> stop{false}, done{false};
};

ClipsPane::~ClipsPane() { stop(); }

void ClipsPane::start(HWND hwnd, float scale, const std::wstring& dir, std::function<void(Page, bool)> show_page) {
  hwnd_ = hwnd;
  scale_ = scale;
  dir_ = dir;
  show_page_ = std::move(show_page);
  pictures_ = std::make_unique<ClipPictures>(hwnd, kMsgPicture);
  player_ = std::make_unique<ClipPlayer>(hwnd, kMsgPlayer);
  preview_ = std::make_unique<ClipPlayer>(hwnd, kMsgPreview);
  GetLocalTime(&v_.clips.now);
  SetTimer(hwnd, kLookTimer, kLookMs, nullptr);
  look();
}

void ClipsPane::stop() {
  if (!hwnd_) return;
  for (UINT_PTR t = kFirstTimer; t <= kLastTimer; ++t) KillTimer(hwnd_, t);
  if (quiet_) quiet_->stop = true;
  quiet_.reset();
  scan_.reset();
  preview_.reset();
  player_.reset();
  pictures_.reset();
  hwnd_ = nullptr;
}

void ClipsPane::set_dir(const std::wstring& dir) {
  if (dir == dir_) return;
  dir_ = dir;
  scan_.reset();  // of the old folder: its answer is not waited for
  v_.clips.clips.clear();
  v_.clips.scanned = false;
  v_.clips.at = {};
  changed();
  look();
}

void ClipsPane::set_scale(float scale) {
  scale_ = scale;
  const RectI r = v_.layout.video;
  if (v_.shown.open) player_->resize(px(r.w(), r.h()));
  stop_preview();
  changed();
}

void ClipsPane::look() {
  if (scan_ || !hwnd_) return;
  scan_ = std::make_shared<Scan>();
  scan_->hwnd = hwnd_;
  scan_->dir = dir_;
  scan_->before = v_.clips.clips;
  std::thread([s = scan_] {
    s->found = scan_clips(s->dir, s->before);
    s->done = true;
    PostMessageW(s->hwnd, kMsgScan, 0, 0);
  }).detach();
}

void ClipsPane::on_scan() {
  if (!scan_ || !scan_->done) return;  // a folder left meanwhile
  std::vector<ClipFile> found = std::move(scan_->found);
  scan_.reset();
  ClipsView& c = v_.clips;
  const WORD day = c.now.wDay;
  GetLocalTime(&c.now);
  const bool first = !c.scanned;
  c.scanned = true;
  if (found != c.clips) {
    c.at = keep_place(c.at, c.clips, found);
    c.clips = std::move(found);
    forget_question();
    changed();
  } else if (first) {
    changed();  // an empty folder: ALL CLIPS with 0
  } else if (day != c.now.wDay) {
    redraw();
  }
}

Size ClipsPane::px(int w, int h) const {
  return {int(std::lround(double(w) * double(scale_))), int(std::lround(double(h) * double(scale_)))};
}

void ClipsPane::redraw() const { InvalidateRect(hwnd_, nullptr, FALSE); }

void ClipsPane::changed() {
  show_clips(v_);
  if (!hwnd_) return;
  ClipsView& c = v_.clips;
  if (c.playing_cell >= 0) {
    const ClipFile* under = grid_clip(v_, c.playing_cell);
    if (v_.shown.cells <= c.playing_cell || !under || under->path != previewed_) {
      stop_preview();
      await_preview();
    }
  }
  // What is on screen first, then the grid's next row.
  std::vector<ClipFile> want;
  auto add = [&](const ClipFile* f) {
    if (f) want.push_back(*f);
  };
  if (v_.shown.open) want.push_back(c.open.file);
  if (v_.page == Page::Clips && !v_.shown.open) {
    for (int i = 0; i < kGridCells + kGridCols; ++i) add(grid_clip(v_, i));
  } else {
    for (int i = 0; i <= kRecentClips; ++i) add(recent_clip(v_, i));
  }
  pictures_->want(want, px(kCellW, kCellH));
  take_pictures();
}

void ClipsPane::take_pictures() {
  ClipsView& c = v_.clips;
  for (int i = 0; i < kRecentClips; ++i) {
    const ClipFile* f = recent_clip(v_, i);
    c.recent[size_t(i)] = f ? pictures_->get(*f) : nullptr;
  }
  for (int i = 0; i < kGridCells; ++i) {
    const ClipFile* f = grid_clip(v_, i);
    c.cell[size_t(i)] = f ? pictures_->get(*f) : nullptr;
  }
  if (v_.shown.open && !c.open.known) know();
  redraw();
}

void ClipsPane::know() {
  OpenClip& o = v_.clips.open;
  const auto entry = pictures_->get(o.file);
  if (!entry || entry->facts.ms <= 0) return;  // not read yet, or it cannot be: the player says so
  o.known = true;
  o.facts = entry->facts;
  o.ticks = track_ticks(o.facts.tracks);
  o.on.assign(o.facts.tracks.size(), true);
  o.silent.assign(o.facts.tracks.size(), false);
  if (o.facts.w == 0) o.note = L"NO PICTURE";
  show_clips(v_);
  if (o.ticks.empty()) return;
  quiet_ = std::make_shared<Quiet>();
  quiet_->hwnd = hwnd_;
  quiet_->path = o.file.path;
  std::thread([q = quiet_] {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    q->silent = quiet_tracks(q->path, q->stop);
    if (SUCCEEDED(com)) CoUninitialize();
    q->done = true;
    PostMessageW(q->hwnd, kMsgQuiet, 0, 0);
  }).detach();
}

void ClipsPane::on_message(UINT msg, LPARAM) {
  ClipsView& c = v_.clips;
  if (!hwnd_) return;
  if (msg == kMsgScan) {
    on_scan();
  } else if (msg == kMsgPicture) {
    take_pictures();
  } else if (msg == kMsgPlayer) {
    on_player();
  } else if (msg == kMsgPreview) {
    auto f = preview_->latest();
    if (c.playing_cell < 0) return;
    c.playing = std::move(f);
    c.playing_ms = preview_->position_ms();
    redraw();
  } else if (msg == kMsgQuiet) {
    if (!quiet_ || !quiet_->done || !v_.shown.open) return;
    if (quiet_->silent.size() == c.open.silent.size()) c.open.silent = quiet_->silent;
    quiet_.reset();
    redraw();
  }
}

void ClipsPane::on_player() {
  auto f = player_->latest();
  if (!v_.shown.open) return;
  OpenClip& o = v_.clips.open;
  const ClipPlayer::State st = player_->state();
  if (st == ClipPlayer::State::Closed) return;
  o.picture = std::move(f);
  o.playing = dragging_ ? resume_ : st == ClipPlayer::State::Playing || st == ClipPlayer::State::Opening;
  if (!dragging_) o.at_ms = player_->position_ms();
  if (st == ClipPlayer::State::Failed && o.note.empty()) {
    const bool gone = !there(o.file.path);
    note(gone ? L"CLIP NOT FOUND" : L"CANNOT OPEN THIS CLIP");
    if (gone) SetTimer(hwnd_, kGoneTimer, kGoneMs, nullptr);
  }
  redraw();
}

void ClipsPane::note(const wchar_t* text) {
  v_.clips.open.note = text;
  v_.clips.open.picture.reset();
}

void ClipsPane::on_timer(UINT_PTR id) {
  if (!hwnd_) return;
  if (id == kLookTimer) {
    if (!IsIconic(hwnd_)) look();
    return;
  }
  KillTimer(hwnd_, id);
  if (id == kSureTimer) {
    forget_question();
  } else if (id == kGoneTimer) {
    close_clip();
    look();
  } else if (id == kHoverTimer && cell_of(under_) >= 0 && v_.page == Page::Clips && !v_.shown.open) {
    const ClipFile* f = grid_clip(v_, under_.sub);
    if (!f || under_.sub >= v_.shown.cells) return;
    previewed_ = f->path;
    v_.clips.playing_cell = under_.sub;
    preview_->open(f->path, px(kCellW, kCellH), false, true);
  }
}

void ClipsPane::stop_preview() {
  KillTimer(hwnd_, kHoverTimer);
  if (v_.clips.playing_cell < 0) return;
  preview_->close(false);
  v_.clips.playing_cell = -1;
  v_.clips.playing.reset();
  previewed_.clear();
  redraw();
}

void ClipsPane::await_preview() {
  if (cell_of(under_) >= 0) SetTimer(hwnd_, kHoverTimer, kHoverMs, nullptr);
}

void ClipsPane::hover(CtlRef t) {
  const int cell = cell_of(t);
  const bool on_asked = t.ctl == kCtlClipDelete || (cell >= 0 && cell == v_.clips.at.sel - v_.clips.at.grid_top * kGridCols);
  if (v_.clips.sure && !asked_by_key_ && !on_asked) forget_question();
  const bool same = cell >= 0 && cell == cell_of(under_);  // onto or off its DELETE: the clip goes on playing
  under_ = t;
  if (!hwnd_ || same) return;
  stop_preview();
  await_preview();
}

void ClipsPane::open(const ClipFile& c, Page from) {
  const ClipFile file = c;  // `c` may be in a list that changes
  if (v_.shown.open) {
    if (file.path == v_.clips.open.file.path) return;
    from = from_;
  }
  show_page_(Page::Clips, false);
  from_ = from;
  v_.shown.open = true;
  v_.clips.open = {};
  v_.clips.open.file = file;
  v_.clips.open.playing = true;
  v_.focus = kCtlPlay;
  changed();
  const RectI r = v_.layout.video;
  player_->open(file.path, px(r.w(), r.h()), true, false);
}

void ClipsPane::leave() {
  if (!hwnd_) return;
  forget_question();
  stop_preview();
  under_ = {};
  KillTimer(hwnd_, kGoneTimer);
  if (quiet_) quiet_->stop = true;
  quiet_.reset();
  dragging_ = false;
  if (!v_.shown.open) return;
  if (GetCapture() == hwnd_) ReleaseCapture();
  player_->close(false);
  v_.shown.open = false;
  v_.clips.open = {};
}

void ClipsPane::rest() {
  close_clip();
  stop_preview();
}

void ClipsPane::close_clip() {
  if (!v_.shown.open) return;
  show_page_(from_, false);
  v_.focus = from_ == Page::Clips ? kCtlClipGrid : kCtlRecent;
  changed();
}

void ClipsPane::ask(bool by_key) {
  v_.clips.sure = true;
  asked_by_key_ = by_key;
  asked_ = GetTickCount64();
  SetTimer(hwnd_, kSureTimer, kSureMs, nullptr);
  redraw();
}

bool ClipsPane::answered() { return GetTickCount64() - asked_ >= kDoubleClickMs; }

void ClipsPane::forget_question() {
  if (!v_.clips.sure && v_.clips.warning.empty()) return;
  v_.clips.sure = false;
  v_.clips.warning.clear();
  KillTimer(hwnd_, kSureTimer);
  redraw();
}

void ClipsPane::remove(const ClipFile& c) {
  if (deleting_) return;
  deleting_ = true;
  const ClipFile file = c;
  const bool was_open = v_.shown.open, was_playing = v_.clips.open.playing;
  const int64_t at = v_.clips.open.at_ms;
  forget_question();
  stop_preview();
  if (was_open) {
    if (quiet_) quiet_->stop = true;
    player_->close(true);
  }
  const bool found = there(file.path);
  const Deleted d = found ? recycle_clip(file.path, hwnd_) : Deleted::Failed;
  deleting_ = false;
  if (!hwnd_) return;  // closed while Windows asked
  ClipsView& v = v_.clips;
  if (d == Deleted::Yes || !found) {
    const auto it = std::find_if(v.clips.begin(), v.clips.end(), [&](const ClipFile& f) { return f.path == file.path; });
    if (it != v.clips.end()) {
      const std::vector<ClipFile> before = v.clips;
      const ClipFile* sel = grid_clip(v_, v.at.sel - v.at.grid_top * kGridCols);
      if (!sel || sel->path != file.path) {  // opened from RECENT CLIPS
        v.at.group = v.at.group_top = 0;
        v.at.sel = int(it - v.clips.begin());
      }
      v.clips.erase(it);
      v.at = move_selection(keep_place(v.at, before, v.clips), v.clips, 0);
    }
    scan_.reset();  // one that began before the delete would bring it back
    if (was_open) {
      show_page_(Page::Clips, false);
      v_.focus = kCtlClipGrid;
    }
    if (!found) v.warning = L"CLIP NOT FOUND";
    changed();
    return;
  }
  if (was_open && v_.shown.open) {
    const RectI r = v_.layout.video;
    player_->open(file.path, px(r.w(), r.h()), true, false);
    player_->set_tracks(v.open.on.empty() ? std::vector<bool>(64, true) : v.open.on);
    player_->seek(at);
    if (!was_playing) player_->play(false);
  }
  v.warning = d == Deleted::NoBin ? L"THIS DRIVE HAS NO RECYCLE BIN" : L"COULD NOT DELETE THIS CLIP";
  redraw();
}

void ClipsPane::pick_group(int group) {
  ClipPlace& at = v_.clips.at;
  group = std::clamp(group, 0, int(v_.clips.groups.size()) - 1);
  if (group == at.group) return;
  at.group = group;
  at.group_top = std::clamp(at.group_top, group - kGroupRows + 1, group);
  at.grid_top = at.sel = 0;
  changed();
}

void ClipsPane::toggle() { player_->play(!v_.clips.open.playing); }

void ClipsPane::press(CtlRef t, int x) {
  ClipsView& c = v_.clips;
  const bool mouse = x >= 0;
  if (t.ctl >= kCtlTrack0 && t.ctl <= kCtlTrackLast) {
    const int row = t.ctl - kCtlTrack0;
    if (row >= v_.shown.tracks) return;
    const size_t k = size_t(c.open.ticks[size_t(row)].track);
    c.open.on[k] = !c.open.on[k];
    player_->set_tracks(c.open.on);
    return redraw();
  }
  switch (t.ctl) {
    case kCtlRecent: {
      if (mouse) c.at.recent_sel = c.at.recent_top + t.sub;
      if (const ClipFile* f = recent_clip(v_, c.at.recent_sel - c.at.recent_top)) open(*f, v_.page);
      return;
    }
    case kCtlAllClips:
      c.at.group = c.at.group_top = c.at.grid_top = c.at.sel = 0;
      show_page_(Page::Clips, true);
      return;
    case kCtlClipGroup:
      if (mouse) pick_group(c.at.group_top + t.sub);
      return;
    case kCtlClipGrid: {
      if (mouse) c.at.sel = c.at.grid_top * kGridCols + t.sub;
      if (const ClipFile* f = grid_clip(v_, c.at.sel - c.at.grid_top * kGridCols)) open(*f, Page::Clips);
      return;
    }
    case kCtlCellDelete: {
      const int i = c.at.grid_top * kGridCols + t.sub;
      const ClipFile* f = grid_clip(v_, t.sub);
      if (!f) return;
      if (c.sure && !asked_by_key_ && i == c.at.sel) {
        if (answered()) remove(*f);
        return;
      }
      forget_question();
      c.at.sel = i;
      return ask(false);
    }
    case kCtlOpenFolder:
      SHCreateDirectoryExW(nullptr, dir_.c_str(), nullptr);
      ShellExecuteW(hwnd_, L"open", dir_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      return;
    case kCtlPlay: toggle(); return;
    case kCtlSeek:
      if (!mouse || c.open.facts.ms <= 0) return;
      dragging_ = true;
      resume_ = c.open.playing;
      SetCapture(hwnd_);
      player_->play(false);
      drag(x);
      return;
    case kCtlClipFolder:
      if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(c.open.file.path.c_str())) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        ILFree(id);
      } else {
        c.warning = L"CLIP NOT FOUND";
        redraw();
      }
      return;
    case kCtlClipDelete:
      if (!c.sure) ask(false);
      else if (answered()) remove(c.open.file);
      return;
    case kCtlClipClose: close_clip(); return;
    default: return;
  }
}

void ClipsPane::drag(int x) {
  OpenClip& o = v_.clips.open;
  const RectI r = Metrics{scale_, 0, 0}.at(v_.layout.seek);
  const double share = std::clamp(double(x - r.l) / double(std::max(r.w(), 1)), 0.0, 1.0);
  const int64_t ms = std::llround(share * double(o.facts.ms));
  if (ms == o.at_ms) return;
  o.at_ms = ms;
  player_->seek(ms);
  redraw();
}

void ClipsPane::end_drag() {
  if (!dragging_) return;
  dragging_ = false;
  if (GetCapture() == hwnd_) ReleaseCapture();
  if (resume_) player_->play(true);
}

bool ClipsPane::on_key(UINT vk, bool by_mouse, bool again) {
  if (!hwnd_) return false;
  ClipsView& c = v_.clips;
  const bool pressed = vk == VK_SPACE || vk == VK_RETURN;
  const bool answer = asked_by_key_ ? vk == VK_DELETE : pressed && v_.focus == kCtlClipDelete;
  if (!answer) forget_question();
  const int along = vk == VK_RIGHT ? 1 : vk == VK_LEFT ? -1 : 0;
  const int down = vk == VK_DOWN ? 1 : vk == VK_UP ? -1 : 0;

  if (v_.focus == kCtlRecent && down && !by_mouse) {
    c.at = move_recent(c.at, c.clips, down);
    changed();
    return true;
  }
  if (v_.shown.open) {
    if (vk == VK_SPACE && (by_mouse || v_.focus == kCtlPlay || v_.focus == kCtlSeek)) {
      forget_question();
      if (by_mouse) v_.focus = kCtlPlay;  // not what was clicked last: the next Space would press that
      if (!again) toggle();
      return true;
    }
    if (along && (by_mouse || (v_.focus != kCtlPage && v_.focus != kCtlTheme))) {
      if (by_mouse) v_.focus = kCtlPlay;
      player_->step(along);
      return true;
    }
    return pressed && again;  // a held key presses a button once
  }
  if (v_.page != Page::Clips) return false;
  if (v_.focus == kCtlClipGroup && down) {
    pick_group(c.at.group + down);
    return true;
  }
  if (v_.shown.cells == 0 || !(v_.focus == kCtlClipGrid || (by_mouse && v_.focus != kCtlClipGroup))) return false;
  if (along || down) {
    v_.focus = kCtlClipGrid;
    c.at = move_selection(c.at, c.clips, along + down * kGridCols);
    changed();
    return true;
  }
  if (vk == VK_RETURN && v_.focus == kCtlPage) v_.focus = kCtlClipGrid;  // the tab was clicked: the chosen clip opens
  if (vk == VK_DELETE) {
    v_.focus = kCtlClipGrid;
    if (again) return true;
    const ClipFile* f = grid_clip(v_, c.at.sel - c.at.grid_top * kGridCols);
    if (!f) {  // scrolled away: SURE? must show on it first
      c.at = move_selection(c.at, c.clips, 0);
      changed();
      ask(true);
    } else if (!c.sure) {
      ask(true);
    } else if (answered()) {
      remove(*f);
    }
    return true;
  }
  return false;
}

bool ClipsPane::scrolls(int x, int y, const Metrics& m) const {
  const Layout& l = v_.layout;
  const int clips = int(v_.clips.clips.size());
  return (inside(m.at(l.recent_all), x, y) && clips > kRecentClips) ||
         (inside(m.at(l.games_list), x, y) && int(v_.clips.groups.size()) > kGroupRows) ||
         (inside(m.at(l.grid), x, y) && int(v_.clips.members.size()) > kGridCells);
}

void ClipsPane::scroll(int x, int y, const Metrics& m, int notches) {
  const Layout& l = v_.layout;
  ClipPlace& at = v_.clips.at;
  const ClipPlace was = at;
  if (inside(m.at(l.recent_all), x, y)) at.recent_top -= notches;
  else if (inside(m.at(l.games_list), x, y)) at.group_top -= notches;
  else at.grid_top -= notches;
  at = clamp_place(at, v_.clips.clips);
  if (at == was) return;
  forget_question();
  changed();
}

}  // namespace javil
