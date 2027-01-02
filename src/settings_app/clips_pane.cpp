#include "settings_app/clips_pane.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <thread>
#include <utility>

#include "clips/clip_delete.h"
#include "core/moments.h"
#include "core/widgets_logic.h"
#include "shot/shot_output.h"
#include "ui/panel_widgets.h"

namespace javil {

using namespace panel;

namespace {

constexpr UINT kMsgScan = ClipsPane::kFirstMsg, kMsgPicture = kMsgScan + 1, kMsgPlayer = kMsgScan + 2,
               kMsgPreview = kMsgScan + 3, kMsgQuiet = kMsgScan + 4;
static_assert(kMsgQuiet == ClipsPane::kLastMsg);
constexpr UINT_PTR kLookTimer = ClipsPane::kFirstTimer, kHoverTimer = kLookTimer + 1, kSureTimer = kLookTimer + 2,
                   kGoneTimer = kLookTimer + 3, kSaveTimer = kLookTimer + 4;
static_assert(kSaveTimer == ClipsPane::kLastTimer);
constexpr UINT kLookMs = 2000, kHoverMs = 300, kSureMs = 3000, kGoneMs = 2000, kSaveMs = 200;
constexpr ULONGLONG kDoubleClickMs = 400;
constexpr int64_t kLastMs = 2000;
constexpr int64_t kJumpMs = 10'000;  // Shift+Left and Shift+Right
constexpr int64_t kQuietMs = 10 * 60 * 1000;  // a longer session's sound is not read through for silent tracks
constexpr int kCellW = 136, kCellH = 78;  // a picture in the grid; RECENT CLIPS shrinks the same one

bool there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
// On the folder's drive; the folder itself may not be there yet.
std::optional<uint64_t> drive_room(const std::wstring& dir) {
  wchar_t root[1024];
  ULARGE_INTEGER room{};
  if (!GetVolumePathNameW(dir.c_str(), root, DWORD(std::size(root))) || !GetDiskFreeSpaceExW(root, &room, nullptr, nullptr)) return {};
  return room.QuadPart;
}
bool inside(RectI r, int x, int y) { return x >= r.l && x < r.r && y >= r.t && y < r.b; }

}  // namespace

struct ClipsPane::Scan {
  HWND hwnd;
  std::wstring dir;
  std::vector<ClipFile> before, found;
  std::optional<uint64_t> free_bytes;
  std::atomic<bool> done{false};
};

struct ClipsPane::Quiet {
  HWND hwnd;
  std::wstring path;
  std::vector<bool> silent;
  std::atomic<bool> stop{false}, done{false};
};

ClipsPane::~ClipsPane() { stop(); }

void ClipsPane::start(HWND hwnd, float scale, const std::wstring& dir, std::function<void(Page, bool)> show_page,
                      std::function<void()> fit_window) {
  hwnd_ = hwnd;
  scale_ = scale;
  dir_ = dir;
  show_page_ = std::move(show_page);
  fit_window_ = std::move(fit_window);
  pictures_ = std::make_unique<ClipPictures>(hwnd, kMsgPicture);
  player_ = std::make_unique<ClipPlayer>(hwnd, kMsgPlayer);
  preview_ = std::make_unique<ClipPlayer>(hwnd, kMsgPreview);
  GetLocalTime(&v_.clips.now);
  SetTimer(hwnd, kLookTimer, kLookMs, nullptr);
  watch();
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
  stop_preview();
  changed();
  const RectI r = v_.layout.video;
  if (v_.shown.open) player_->resize(px(r.w(), r.h()));
}

void ClipsPane::look() {
  if (scan_ || !hwnd_) return;
  scan_ = std::make_shared<Scan>();
  scan_->hwnd = hwnd_;
  scan_->dir = dir_;
  scan_->before.assign(v_.clips.clips.begin(), v_.clips.clips.begin() + ptrdiff_t(clip_count(v_.clips.clips)));
  std::thread([s = scan_] {
    s->found = scan_clips(s->dir, s->before);
    std::vector<ClipFile> sessions = scan_sessions(sessions_root(s->dir));
    s->found.insert(s->found.end(), std::make_move_iterator(sessions.begin()), std::make_move_iterator(sessions.end()));
    s->free_bytes = drive_room(s->dir);
    s->done = true;
    PostMessageW(s->hwnd, kMsgScan, 0, 0);
  }).detach();
}

void ClipsPane::on_scan() {
  if (!scan_ || !scan_->done) return;  // a folder left meanwhile
  std::vector<ClipFile> found = std::move(scan_->found);
  ClipsView& c = v_.clips;
  const bool room = scan_->free_bytes.value_or(0) >> 20 != c.free_bytes.value_or(0) >> 20;
  c.free_bytes = scan_->free_bytes;
  scan_.reset();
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
  } else if (day != c.now.wDay || room) {
    redraw();
  }
}

Size ClipsPane::px(int w, int h) const {
  return {int(std::lround(double(w) * double(scale_))), int(std::lround(double(h) * double(scale_)))};
}

void ClipsPane::redraw() const { InvalidateRect(hwnd_, nullptr, FALSE); }

void ClipsPane::changed() {
  if (hwnd_ && v_.shown.large != was_large_) {
    was_large_ = v_.shown.large;
    fit_window_();
  }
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
  o.bar = {0, o.facts.ms};
  o.ticks = track_ticks(o.facts.tracks);
  o.shape = {{o.facts.w, o.facts.h}, o.facts.fps, o.facts.ms, o.file.bytes, int(o.facts.tracks.size())};
  o.edits = no_edits(o.shape);
  o.silent.assign(o.facts.tracks.size(), false);
  if (o.facts.w == 0) o.note = L"NO PICTURE";
  show_clips(v_);
  if (o.ticks.empty() || (o.file.session && o.facts.ms > kQuietMs)) return;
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
  o.playing = !follows() ? resume_ : st == ClipPlayer::State::Playing || st == ClipPlayer::State::Opening;
  if (follows()) {
    o.at_ms = player_->position_ms();
    if (follow_) show_bar(follow_bar(o.bar, o.facts.ms, o.at_ms));
  }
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
    if (!v_.clips.save.running) watch();
    return;
  }
  if (id == kSaveTimer) return watch();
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
    if ((file.path == v_.clips.open.file.path && !on_picture()) || !may_leave(file.path)) return;
    if (!on_picture()) from = from_;
  }
  show_page_(Page::Clips, false);
  from_ = from;
  begin(file);
}

void ClipsPane::open_last() {
  if (!hwnd_ || clip_count(v_.clips.clips) == 0 || v_.shown.open) return;
  forget_question();
  begin(ClipFile(v_.clips.clips.front()));
}

void ClipsPane::begin(const ClipFile& file) {
  v_.shown.open = true;
  v_.clips.open = {};
  v_.clips.open.file = file;
  hold_ = file.session ? std::make_unique<SessionHold>(file.path) : nullptr;
  v_.clips.open.playing = true;
  follow_ = true;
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
  drag_ = Drag::None;
  copy_next_.clear();
  if (!v_.shown.open) return;
  if (GetCapture() == hwnd_) ReleaseCapture();
  player_->close(false);
  hold_.reset();
  ClipsView& c = v_.clips;
  if (!c.save.running && c.save.clip == c.open.file.path) c.save = {};  // how its save went has been read
  v_.shown.open = v_.shown.large = false;
  v_.clips.open = {};
}

void ClipsPane::rest() {
  if (unsaved()) {
    player_->play(false);
    return;
  }
  close_clip();
  stop_preview();
}

void ClipsPane::hide() {
  leave();
  v_.hover = {};
  if (v_.focus >= kCtlClipCopy && v_.focus <= kCtlClipLast) v_.focus = kCtlLastClip;
  changed();
}

void ClipsPane::close_clip() {
  if (!v_.shown.open) return;
  if (on_picture()) return hide();
  show_page_(from_, false);
  v_.focus = from_ == Page::Clips ? kCtlClipGrid : kCtlRecent;
  changed();
}

void ClipsPane::set_large(bool on) {
  if (!hwnd_ || !v_.shown.open || v_.shown.large == on) return;
  v_.shown.large = on;
  changed();
  const std::vector<int> stops = stops_of(v_);
  if (std::find(stops.begin(), stops.end(), v_.focus) == stops.end()) v_.focus = kCtlClipLarger;
  const RectI r = v_.layout.video;
  player_->resize(px(r.w(), r.h()));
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
  if (!v_.clips.sure && !v_.clips.leaving && v_.clips.warning.empty()) return;
  v_.clips.sure = v_.clips.leaving = false;
  leave_to_.clear();
  v_.clips.warning.clear();
  KillTimer(hwnd_, kSureTimer);
  redraw();
}

void ClipsPane::mouse_on(int ctl) {
  const bool leaves = ctl == kCtlClipClose || ctl == kCtlRecent || ctl == kCtlAllClips || ctl == kCtlPage || ctl == kCtlClose;
  if (v_.clips.leaving ? !leaves : ctl != kCtlClipDelete && ctl != kCtlCellDelete) forget_question();
}

bool ClipsPane::unsaved() const {
  const OpenClip& o = v_.clips.open;
  return v_.shown.edits && anything_changed(o.edits, o.shape) && o.saved != o.edits;
}

bool ClipsPane::may_leave(const std::wstring& to) {
  if (!unsaved()) return true;
  if (v_.clips.leaving && leave_to_ == to) return answered();
  forget_question();
  leave_to_ = to;
  v_.clips.leaving = true;
  v_.clips.warning = L"LEAVE WITHOUT SAVING?";
  asked_ = GetTickCount64();
  SetTimer(hwnd_, kSureTimer, kSureMs, nullptr);
  redraw();
  return false;
}

void ClipsPane::edited() {
  if (!v_.clips.save.running) v_.clips.save = {};
  show_clips(v_);
  redraw();
}

void ClipsPane::play_range() {
  const OpenClip& o = v_.clips.open;
  if (v_.shown.edits) player_->set_range(o.edits.trim.from, o.edits.trim.to < o.facts.ms ? o.edits.trim.to : 0);
}

// The handle goes to `ms` and the picture there shows: the first one kept, or the last.
void ClipsPane::move_handle(bool end, int64_t ms) {
  OpenClip& o = v_.clips.open;
  const ClipTrim was = o.edits.trim;
  o.edits.trim = end ? move_end(was, ms, o.facts.ms) : move_start(was, ms, o.facts.ms);
  if (o.edits.trim == was) return;
  play_range();
  o.at_ms = end ? o.edits.trim.to : o.edits.trim.from;
  player_->seek(o.at_ms);
  if (!dragging() && (o.at_ms < o.bar.from || o.at_ms > o.bar.to)) show_bar(follow_bar(o.bar, o.facts.ms, o.at_ms));
  edited();
}

void ClipsPane::show_bar(BarRange r) {
  if (r == v_.clips.open.bar) return;
  v_.clips.open.bar = r;
  show_clips(v_);
  redraw();
}

void ClipsPane::follow() {
  const OpenClip& o = v_.clips.open;
  follow_ = true;
  show_bar(follow_bar(o.bar, o.facts.ms, o.at_ms));
}

void ClipsPane::jump(int64_t ms) {
  v_.clips.open.at_ms = ms;
  player_->seek(ms);
  follow();
  redraw();
}

void ClipsPane::pick_shape(CropShape s) {
  OpenClip& o = v_.clips.open;
  if (!v_.shown.edits || o.edits.shape == s) return;
  o.edits.shape = s;
  o.edits.crop = s == CropShape::Off ? RectI{} : crop_start(s, o.shape.size);
  edited();
}

void ClipsPane::pick_size(SaveSize s) {
  OpenClip& o = v_.clips.open;
  if (!v_.shown.edits) return;
  const SizeRange r = edit_range(o.edits, o.shape);
  if (o.edits.size == s || (s == SaveSize::Share && !share_fits(o)) || (s == SaveSize::Custom && r.lo >= r.hi)) return;
  if (s == SaveSize::Custom && o.edits.custom == 0) o.edits.custom = (r.lo + r.hi) / 2;
  o.edits.size = s;
  edited();
}

void ClipsPane::step_shape(int delta) { pick_shape(CropShape(radio_move(int(v_.clips.open.edits.shape), 6, delta))); }

void ClipsPane::step_size(int delta) {
  const SaveSize was = v_.clips.open.edits.size;
  for (int i = 1; i < 3 && v_.clips.open.edits.size == was; ++i)  // past one that is greyed out
    pick_size(SaveSize(radio_move(int(was), 3, delta * i)));
}

void ClipsPane::toggle_track(int row) {
  OpenClip& o = v_.clips.open;
  if (row < 0 || row >= v_.shown.tracks) return;
  const size_t k = size_t(o.ticks[size_t(row)].track);
  o.edits.on[k] = !o.edits.on[k];
  player_->set_tracks(o.edits.on);
  edited();
}

void ClipsPane::save() {
  ClipsView& c = v_.clips;
  if (!can_save(c)) return;
  OpenClip& o = c.open;
  c.save = {};
  c.save.clip = o.file.path;
  if (export_.start(export_request(o.file.path, o.edits, o.shape))) {
    o.saved = o.edits;  // it goes on whatever happens here
    c.save.running = true;
    SetTimer(hwnd_, kSaveTimer, kSaveMs, nullptr);
  } else {
    c.save.phase = kExportFailed;
    c.save.failure = ExportFailure::Other;
  }
  redraw();
}

void ClipsPane::say(const wchar_t* text) {
  forget_question();
  v_.clips.warning = text;
  SetTimer(hwnd_, kSureTimer, kSureMs, nullptr);
  redraw();
}

void ClipsPane::put_on_clipboard(const std::wstring& path, const wchar_t* done) {
  say(!there(path) ? L"CLIP NOT FOUND" : copy_file(hwnd_, path) ? done : L"COULD NOT COPY THIS CLIP");
}

void ClipsPane::copy() {
  ClipsView& c = v_.clips;
  OpenClip& o = c.open;
  copy_next_.clear();
  if (!v_.shown.edits || !anything_changed(o.edits, o.shape)) return put_on_clipboard(o.file.path, L"COPIED");
  const bool saved = o.saved == o.edits && c.save.clip == o.file.path;
  if (saved && !c.save.running && c.save.phase == kExportDone) return put_on_clipboard(c.save.made, L"COPIED THE NEW CLIP");
  if (!(saved && c.save.running)) {
    if (c.save.running) return say(L"WAIT UNTIL THE OTHER CLIP IS SAVED");
    if (!can_save(c)) return say(L"TOO LONG FOR 20 MB. TRIM IT SHORTER.");
    save();
    if (!c.save.running) return say(L"NOT COPIED: COULD NOT SAVE IT");
  }
  copy_next_ = o.file.path;
  say(L"SAVING IT FIRST, THEN COPYING");
}

void ClipsPane::watch() {
  ClipsView& c = v_.clips;
  const bool was = c.save.running;
  const ExportNow now = export_.look();
  if (!was && !now.running) return;
  c.save = now;
  if (now.running) {
    if (!was) SetTimer(hwnd_, kSaveTimer, kSaveMs, nullptr);
  } else {
    KillTimer(hwnd_, kSaveTimer);
    if (now.phase != kExportDone && v_.shown.open && now.clip == c.open.file.path) c.open.saved.reset();
    const std::wstring of = std::exchange(copy_next_, {});  // before look(), which can put another clip in LAST CLIP
    look();
    if (!of.empty() && of == now.clip) {
      if (now.phase == kExportDone) put_on_clipboard(now.made, L"COPIED THE NEW CLIP");
      else say(now.phase == kExportCancelled ? L"CANCELLED. NOTHING WAS COPIED." : L"NOT COPIED: COULD NOT SAVE IT");
    }
  }
  redraw();
}

void ClipsPane::undo() {
  ClipsView& c = v_.clips;
  if (c.save.running) return export_.cancel();
  OpenClip& o = c.open;
  if (!anything_changed(o.edits, o.shape) && o.edits == no_edits(o.shape)) return;
  o.edits = no_edits(o.shape);
  play_range();
  player_->set_tracks(o.edits.on);
  edited();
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
      if (!sel || sel->path != file.path) {  // opened from RECENT CLIPS, or scrolled away
        v.at.group = file.session ? int(v.groups.size()) - 1 : 0;
        v.at.group_top = 0;
        v.at.sel = int(it - v.clips.begin()) - (file.session ? int(clip_count(v.clips)) : 0);
      }
      v.clips.erase(it);
      v.at = move_selection(keep_place(v.at, before, v.clips), v.clips, 0);
    }
    scan_.reset();  // one that began before the delete would bring it back
    if (was_open && on_picture()) {
      hide();
    } else if (was_open) {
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
    player_->set_tracks(v.open.edits.on.empty() ? std::vector<bool>(64, true) : v.open.edits.on);
    play_range();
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

void ClipsPane::toggle() {
  const bool on = !v_.clips.open.playing;
  if (on) follow_ = true;
  player_->play(on);
}

void ClipsPane::press(CtlRef t, int x, int y) {
  ClipsView& c = v_.clips;
  const bool mouse = x >= 0;
  if (t.ctl >= kCtlTrack0 && t.ctl <= kCtlTrackLast) {
    return toggle_track(t.ctl - kCtlTrack0);
  }
  switch (t.ctl) {
    case kCtlRecent: {
      if (mouse) c.at.recent_sel = c.at.recent_top + t.sub;
      if (const ClipFile* f = recent_clip(v_, c.at.recent_sel - c.at.recent_top)) open(*f, v_.page);
      return;
    }
    case kCtlAllClips:
      if (!may_leave(L"all")) return;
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
      if (mouse && c.open.facts.ms > 0) start_drag(Drag::Seek, x, y);
      return;
    case kCtlBarStrip:
      if (mouse) start_drag(Drag::Strip, x, y);
      return;
    case kCtlTrimFrom:
    case kCtlTrimTo:
      if (mouse) start_drag(t.ctl == kCtlTrimTo ? Drag::To : Drag::From, x, y);
      return;
    case kCtlCropBox:
      if (mouse) start_drag(Drag::Box, x, y);
      return;
    case kCtlCrop: return pick_shape(CropShape(t.sub));
    case kCtlSaveAs: return pick_size(SaveSize(t.sub));
    case kCtlSaveBytes:
      if (const SizeRange r = edit_range(c.open.edits, c.open.shape); mouse && r.lo < r.hi) start_drag(Drag::Bytes, x, y);
      return;
    case kCtlSaveClip: return save();
    case kCtlSaveUndo: return undo();
    case kCtlClipLarger: return set_large(!v_.shown.large);
    case kCtlClipCopy: return copy();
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
    case kCtlClipClose:
      if (may_leave(L"close")) close_clip();
      return;
    default: return;
  }
}

void ClipsPane::start_drag(Drag d, int x, int y) {
  const OpenClip& o = v_.clips.open;
  grab_x_ = x, grab_y_ = y;
  const Metrics m{scale_, 0, v_.scroll};
  if (d == Drag::Box) {
    const RectI p = picture_rect(v_, m), c = o.edits.crop;
    if (p.w() <= 0 || p.h() <= 0) return;
    grabbed_ = c;
    auto px = [](int v, int lo, int room, int all) { return lo + int(std::lround(double(v) * room / all)); };
    const RectI b{px(c.l, p.l, p.w(), o.shape.size.w), px(c.t, p.t, p.h(), o.shape.size.h),
                  px(c.r, p.l, p.w(), o.shape.size.w), px(c.b, p.t, p.h(), o.shape.size.h)};
    const int reach = m.S(10);
    const bool right = std::abs(x - b.r) < std::abs(x - b.l), bottom = std::abs(y - b.b) < std::abs(y - b.t);
    corner_ = (right ? 1 : 0) + (bottom ? 2 : 0);
    if (std::abs(x - (right ? b.r : b.l)) <= reach && std::abs(y - (bottom ? b.b : b.t)) <= reach) d = Drag::Corner;
    else if (!inside(b, x, y)) return;
  }
  if (d == Drag::From || d == Drag::To) {  // it does not jump to the mouse
    const RectI h = m.at(trim_handle(v_.layout, d == Drag::To ? v_.shown.to : v_.shown.from, d == Drag::To));
    grab_x_ = x - (d == Drag::To ? h.l : h.r);
  }
  if (d == Drag::Seek) {
    const int i = moment_under(v_.layout, o.facts.moments, o.bar, int(std::lround(float(x) / scale_)));
    held_moment_ = i < 0 ? -1 : o.facts.moments[size_t(i)];
  }
  if (d == Drag::Strip) {  // taken by its part, that does not jump to the mouse; beside it, its middle does
    const RectI s = m.at(bar_strip(v_.layout)), part = m.at(bar_strip_part(v_.layout, o.bar, o.facts.ms));
    const double middle = double(o.bar.from + o.bar.to) / 2 / double(std::max<int64_t>(o.facts.ms, 1));
    grab_x_ = x >= part.l && x < part.r ? x - s.l - int(std::lround(middle * s.w())) : 0;
    follow_ = false;
  }
  drag_ = d;
  resume_ = o.playing;
  SetCapture(hwnd_);
  if (!follows()) player_->play(false);
  if (d == Drag::Seek || d == Drag::Bytes || (d == Drag::Strip && grab_x_ == 0)) drag(x, y);
  else if (d == Drag::From || d == Drag::To) player_->seek(d == Drag::To ? o.edits.trim.to : o.edits.trim.from);
}

void ClipsPane::drag(int x, int y) {
  OpenClip& o = v_.clips.open;
  const Metrics m{scale_, 0, v_.scroll};
  if (drag_ == Drag::Bytes) {
    const SizeRange r = edit_range(o.edits, o.shape);
    if (r.lo >= r.hi) return;
    constexpr uint64_t kStep = 100'000;
    o.edits.custom = uint64_t(slider_value_at(m.at(v_.layout.size_slider), x, int(r.lo / kStep), int(r.hi / kStep), 1, scale_)) * kStep;
    o.edits.custom = std::clamp(o.edits.custom, r.lo, r.hi);
    o.edits.size = SaveSize::Custom;
    return edited();
  }
  if (drag_ == Drag::Box || drag_ == Drag::Corner) {
    const RectI p = picture_rect(v_, m);
    if (p.w() <= 0 || p.h() <= 0) return;
    const int dx = int(std::lround(double(x - grab_x_) * o.shape.size.w / p.w())),
              dy = int(std::lround(double(y - grab_y_) * o.shape.size.h / p.h()));
    const RectI g = grabbed_, was = o.edits.crop;
    o.edits.crop = drag_ == Drag::Box ? crop_move(g, dx, dy, o.shape.size)
                                      : crop_corner(g, corner_, (corner_ % 2 ? g.r : g.l) + dx, (corner_ / 2 ? g.b : g.t) + dy,
                                                    o.edits.shape, o.shape.size);
    if (!(was == o.edits.crop)) edited();
    return;
  }
  const RectI r = m.at(v_.layout.seek);
  if (drag_ != Drag::Seek) x -= grab_x_;
  if (drag_ == Drag::Strip) return show_bar(slide_bar(o.bar, o.facts.ms, double(x - r.l) / double(std::max(r.w(), 1))));
  const double share = std::clamp(double(x - r.l) / double(std::max(r.w(), 1)), 0.0, 1.0);
  int64_t ms = bar_ms(o.bar, share);
  if (drag_ == Drag::Seek && held_moment_ >= 0) {
    if (std::abs(x - grab_x_) <= m.S(3)) ms = held_moment_;
    else held_moment_ = -1;
  }
  if (drag_ != Drag::Seek) {
    if (x != (drag_ == Drag::To ? r.l : r.r)) move_handle(drag_ == Drag::To, ms);
    return;
  }
  const int64_t at = v_.shown.edits ? std::clamp(ms, o.edits.trim.from, o.edits.trim.to) : ms;
  if (at == o.at_ms) return;
  o.at_ms = at;
  player_->seek(at);
  redraw();
}

void ClipsPane::end_drag() {
  if (!dragging()) return;
  const Drag was = std::exchange(drag_, Drag::None);
  if (GetCapture() == hwnd_) ReleaseCapture();
  if (was == Drag::Seek || was == Drag::From) follow();
  if (was == Drag::To) follow_ = false;  // it may play from before the stretch where the handle was put
  if (!resume_ || (was != Drag::Seek && was != Drag::From && was != Drag::To)) return;
  const ClipTrim t = v_.clips.open.edits.trim;
  if (was == Drag::To) player_->seek(std::max(t.from, t.to - kLastMs));  // how it ends now
  player_->play(true);
}

bool ClipsPane::on_key(UINT vk, bool by_mouse, bool again) {
  if (!hwnd_) return false;
  ClipsView& c = v_.clips;
  if (vk == 'C' && GetKeyState(VK_CONTROL) < 0 && v_.shown.open) {
    if (!again) copy();
    return true;
  }
  if (vk == 'F' && GetKeyState(VK_CONTROL) >= 0 && v_.shown.open) {
    if (!again) set_large(!v_.shown.large);
    return true;
  }
  const bool pressed = vk == VK_SPACE || vk == VK_RETURN;
  const bool answer = asked_by_key_ ? vk == VK_DELETE : pressed && v_.focus == kCtlClipDelete;
  if (vk == VK_ESCAPE && again && unsaved()) return true;  // held: not an answer
  if (c.leaving ? !(vk == VK_ESCAPE || pressed || (v_.focus == kCtlPage && (vk == VK_LEFT || vk == VK_RIGHT))) : !answer)
    forget_question();
  const int along = vk == VK_RIGHT ? 1 : vk == VK_LEFT ? -1 : 0;
  const int down = vk == VK_DOWN ? 1 : vk == VK_UP ? -1 : 0;

  if (v_.focus == kCtlRecent && down && !by_mouse) {
    c.at = move_recent(c.at, c.clips, down);
    changed();
    return true;
  }
  if (v_.shown.open && (!on_picture() || (v_.focus >= kCtlClipCopy && v_.focus <= kCtlClipLast))) {
    if (!by_mouse && (v_.focus == kCtlLastCrop || v_.focus == kCtlLastSize) && (along || (pressed && !again))) return false;  // the window steps them
    if (vk == VK_SPACE && (by_mouse || v_.focus == kCtlPlay || v_.focus == kCtlSeek)) {
      forget_question();
      if (by_mouse) v_.focus = kCtlPlay;  // not what was clicked last: the next Space would press that
      if (!again) toggle();
      return true;
    }
    OpenClip& o = c.open;
    const ClipTrim kept = v_.shown.edits ? o.edits.trim : ClipTrim{0, o.facts.ms};
    if (along && GetKeyState(VK_SHIFT) < 0 && (by_mouse || (v_.focus != kCtlPage && v_.focus != kCtlTheme))) {
      if (by_mouse) v_.focus = kCtlPlay;
      if (o.known) jump(std::clamp(o.at_ms + along * kJumpMs, kept.from, kept.to));
      return true;
    }
    if (v_.shown.edits && (vk == 'I' || vk == 'O')) {
      if (!again) move_handle(vk == 'O', o.at_ms + (vk == 'O' ? 1000 / std::max(o.facts.fps, 1) : 0));  // with the picture shown
      return true;
    }
    if (v_.shown.edits && !by_mouse) {
      const int step = along ? along : down;
      switch (v_.focus) {
        case kCtlCropBox:
          if (!step) break;
          o.edits.crop = crop_move(o.edits.crop, along * 16, down * 16, o.shape.size);
          edited();
          return true;
        case kCtlCrop:
          if (step) step_shape(step);
          if (step || pressed) return true;
          break;
        case kCtlSaveAs:
          if (step) step_size(step);
          if (step || pressed) return true;
          break;
        case kCtlSaveBytes:
          if (along) {
            const SizeRange r = edit_range(o.edits, o.shape);
            const uint64_t by = std::max<uint64_t>((r.hi - r.lo) / 50, 100'000), now = std::clamp(edit_target(o.edits, o.shape).bytes, r.lo, r.hi);
            if (r.lo >= r.hi) return true;
            o.edits.size = SaveSize::Custom;
            o.edits.custom = along > 0 ? std::min(r.hi, now + by) : now > r.lo + by ? now - by : r.lo;
            edited();
            return true;
          }
          break;
        case kCtlTrimFrom:
        case kCtlTrimTo:
          if (along) {
            const bool end = v_.focus == kCtlTrimTo;
            player_->play(false);
            move_handle(end, (end ? o.edits.trim.to : o.edits.trim.from) + along * 1000 / std::max(o.facts.fps, 1));
            return true;
          }
          break;
      }
      if (pressed && (v_.focus == kCtlCropBox || v_.focus == kCtlSaveBytes || v_.focus == kCtlTrimFrom || v_.focus == kCtlTrimTo)) return true;
    }
    if (along && (by_mouse || (v_.focus != kCtlPage && v_.focus != kCtlTheme))) {
      if (by_mouse) v_.focus = kCtlPlay;
      follow_ = true;
      player_->step(along);
      return true;
    }
    const bool steps = v_.focus == kCtlPage || v_.focus == kCtlTheme || v_.focus == kCtlLastCrop || v_.focus == kCtlLastSize;
    if (down && !o.facts.moments.empty() && (by_mouse || !steps)) {  // the next marked moment, or the one before
      if (by_mouse) v_.focus = kCtlPlay;
      if (const auto to = step_moment(o.facts.moments, kept.from, kept.to, o.at_ms, down, o.playing)) jump(*to);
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

bool ClipsPane::on_bar(int x, int y, const Metrics& m) const {
  const OpenClip& o = v_.clips.open;
  const RectI s = v_.layout.seek;
  return v_.shown.open && o.known && bar_zooms(o.facts.ms) && inside(m.at({s.l - 6, s.t - 2, s.r + 6, s.b + 6}), x, y);
}

bool ClipsPane::scrolls(int x, int y, const Metrics& m) const {
  if (on_bar(x, y, m)) return true;
  const Layout& l = v_.layout;
  const int clips = int(clip_count(v_.clips.clips));
  return (inside(m.at(l.recent_all), x, y) && clips > kRecentClips) ||
         (inside(m.at(l.games_list), x, y) && int(v_.clips.groups.size()) > kGroupRows) ||
         (inside(m.at(l.grid), x, y) && int(v_.clips.members.size()) > kGridCells);
}

void ClipsPane::scroll(int x, int y, const Metrics& m, int notches) {
  if (on_bar(x, y, m)) {
    const OpenClip& o = v_.clips.open;
    const RectI r = m.at(v_.layout.seek);
    const BarRange b = zoom_bar(o.bar, o.facts.ms, std::clamp(double(x - r.l) / double(std::max(r.w(), 1)), 0.0, 1.0), notches);
    if (b == BarRange{0, o.facts.ms}) follow_ = true;
    else if (o.at_ms < b.from || o.at_ms > b.to) follow_ = false;  // looking elsewhere
    return show_bar(b);
  }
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
