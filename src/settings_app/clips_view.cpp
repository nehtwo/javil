#include "settings_app/clips_view.h"

#include <algorithm>
#include <cmath>

#include "core/replay_logic.h"
#include "settings_app/panel_painter.h"

namespace javil::panel {
namespace {

// Gfx::video_frame slots; the webcam's is 0.
constexpr int kRecentSlot = 10, kCellSlot = 20, kOpenSlot = 40, kPlayingSlot = 41;
constexpr RectI kRecentGround{640, 58, 779, 452}, kTopLine{31, 58, 636, 84};

std::wstring when_of(const ClipFile& c, const SYSTEMTIME& now) {
  const FILETIME f{DWORD(c.written), DWORD(c.written >> 32)};
  SYSTEMTIME utc{}, local{};
  FileTimeToSystemTime(&f, &utc);
  SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
  return clip_when(local, now);
}
std::wstring size_of(uint64_t bytes) { return replay_size_text(std::max<uint64_t>(bytes, 1'000'000)); }

// Where a w x h picture goes in `r`: as large as fits, in the middle. A few pixels short of an edge reach it.
RectI fitted(RectI r, int w, int h) {
  const Size s = fit_inside({w, h}, {r.w(), r.h()});
  auto span = [](int lo, int room, int want) {
    if (want * 20 >= room * 19) want = room;
    return std::pair{lo + (room - want) / 2, lo + (room - want) / 2 + want};
  };
  const auto [l, rr] = span(r.l, r.w(), s.w);
  const auto [t, b] = span(r.t, r.h(), s.h);
  return {l, t, rr, b};
}

void picture(const PaintKit& k, int slot, RectI d, const ClipFrame& f) {
  const RectI p = k.m.at(d);
  k.g.fill(p, k.pc.screen);
  k.g.video_frame(slot, f.w, f.h, f.px, {0, 0, f.w, f.h}, fitted(p, f.w, f.h), f.id);
}

void centred(const PaintKit& k, std::wstring_view s, RectI d) {
  const int w = text_w(s.size()), x = (d.l + d.r - w) / 2, y = (d.t + d.b) / 2 - kLine / 2;
  const RectI r{x, y, x + w, y + kLine};
  plate(k.g, k.m.at(r), k.scr, k.sc);
  label(k.g, s, k.m.at(r), k.scr, k.sc);
}

// A line with `left` cut short where `right` needs the room.
void pair_line(const PaintKit& k, const std::wstring& left, const std::wstring& right, RectI d, Ink c) {
  const int room = d.w() / text_w(1) - (right.empty() ? 0 : int(right.size()) + 1);
  label(k.g, device_label(left, size_t(std::max(room, 0))), k.m.at(d), c, k.sc);
  label(k.g, right, k.m.at(d), c, k.sc, TextStyle::Right);
}

struct Cell {
  const ClipFile& file;
  const ClipPictures::Entry* entry;  // null: being read
  bool selected, hover, focus;
  bool sure = false;
  int del = 0;  // DELETE: 0 hidden, 1 shown, 2 under the mouse
  const ClipFrame* playing = nullptr;
  int64_t playing_ms = 0;
};

void paint_cell(const PaintKit& k, const ClipRects& r, int slot, const Cell& c) {
  const int u = design_px(1, k.sc);
  const RectI d = r.picture, p = k.m.at(d);
  const ClipFrame* still = c.entry && c.entry->picture.w ? &c.entry->picture : nullptr;
  if (c.playing) {
    picture(k, kPlayingSlot, d, *c.playing);
  } else if (still) {
    picture(k, slot, d, *still);
  } else {
    k.g.fill(p, k.pc.screen);
    k.g.dither_cover(p, k.pc.screen_ink, 0.25f, u);
    if (c.entry) centred(k, FAILED(c.entry->hr) ? L"CANNOT OPEN" : L"NO PICTURE", d);
  }
  if (c.playing) {
    const std::wstring at = clip_length(c.playing_ms);
    const RectI t{d.l + 5, d.t + 4, d.l + 5 + text_w(at.size()), d.t + 4 + kLine};
    plate(k.g, k.m.at(t), k.scr, k.sc);
    label(k.g, at, k.m.at(t), k.scr, k.sc);
    const int64_t all = c.entry ? std::max<int64_t>(c.entry->facts.ms, 1) : 1;
    k.g.fill(k.m.at({d.l, d.b - 7, d.r, d.b}), k.pc.screen);
    const int w = int((d.w() - 4) * std::min(c.playing_ms, all) / all);
    k.g.fill(k.m.at({d.l + 2, d.b - 5, d.l + 2 + w, d.b - 2}), k.pc.screen_ink);
  }
  k.g.frame(p, k.pc.screen_ink, u);
  if (c.selected) k.g.frame(k.m.at({d.l - 3, d.t - 3, d.r + 3, d.b + 3}), k.pc.screen_ink, 2 * u);
  else if (c.hover) k.g.frame(k.m.at({d.l - 2, d.t - 2, d.r + 2, d.b + 2}), k.pc.screen_ink, u);

  if (c.del) button(k.g, k.m.at(cell_delete(r)), c.sure ? L"SURE?" : L"DELETE", {c.del == 2, false, 0}, k.scr, k.sc);
  const Ink ink = c.selected ? Ink{k.pc.screen_ink, k.pc.screen} : k.scr;
  if (c.selected) k.g.fill(k.m.at({r.all.l, r.line1.t, r.all.r, r.all.b}), k.pc.screen_ink);
  const bool read = c.entry && c.entry->facts.ms > 0;
  pair_line(k, when_of(c.file, k.v.clips.now), read ? clip_length(c.entry->facts.ms) : L"", r.line1, ink);
  if (r.line2.w() > 0) {
    if (c.sure) label(k.g, L"SURE?", k.m.at(r.line2), ink, k.sc);
    else pair_line(k, clip_label(c.file), size_of(c.file.bytes), r.line2, ink);
  }
  if (c.focus) focus_outline(k.g, k.m.at(r.all), k.scr, k.sc);
}

void paint_recent(const PaintKit& k) {
  const View& v = k.v;
  const Layout& l = v.layout;
  if (k.plates) return k.g.fill(k.m.at(kRecentGround), k.pc.screen);
  label(k.g, L"RECENT CLIPS", k.m.at(l.recent_head), k.scr, k.sc);
  const State st = k.state(kCtlRecent);
  for (int i = 0; i < v.shown.recent; ++i) {
    const ClipFile& c = *recent_clip(v, i);
    paint_cell(k, l.recent[size_t(i)], kRecentSlot + i,
               {c, v.clips.recent[size_t(i)].get(), v.shown.open && c.path == v.clips.open.file.path,
                st.hover && st.hover_part == i, st.focus && v.clips.at.recent_top + i == v.clips.at.recent_sel});
  }
  if (v.shown.recent == 0 && v.clips.scanned)
    label(k.g, L"NO CLIPS YET", k.m.at({l.recent_all.l, l.recent_all.t + 30, l.recent_all.r, l.recent_all.t + 30 + kLine}),
          k.scr, k.sc, TextStyle::Center);
  k.push(kCtlAllClips, l.all_clips, L"ALL CLIPS", k.scr);
}

void paint_grid(const PaintKit& k) {
  const View& v = k.v;
  const ClipsView& c = v.clips;
  const Layout& l = v.layout;
  if (k.plates) return;
  heading(k.g, L"GAMES", k.m.at(l.games_list_head), k.scr, k.sc);
  const int groups = int(c.groups.size());
  if (groups > kGroupRows) {
    const std::wstring where = std::to_wstring(c.at.group_top + 1) + L"-" + std::to_wstring(c.at.group_top + v.shown.groups) +
                               L" OF " + std::to_wstring(groups);
    label(k.g, where, k.m.at({l.games_list_head.r, l.games_list_head.t, l.games_list.r - 3, l.games_list_head.b}), k.scr, k.sc,
          TextStyle::Right);
  }
  const State in_list = k.state(kCtlClipGroup);
  for (int i = 0; i < v.shown.groups; ++i) {
    const ClipGroup& g = c.groups[size_t(c.at.group_top + i)];
    const RectI d = l.group[size_t(i)];
    const bool chosen = c.at.group_top + i == c.at.group;
    if (chosen) k.g.fill(k.m.at(d), k.pc.screen_ink);
    else if (in_list.hover && in_list.hover_part == i) k.g.frame(k.m.at(d), k.pc.screen_ink, design_px(1, k.sc));
    const int mid = (d.t + d.b - kLine) / 2;
    pair_line(k, clip_group_label(g), std::to_wstring(g.count), {d.l + 4, mid, d.r - 4, mid + kLine},
              chosen ? Ink{k.pc.screen_ink, k.pc.screen} : k.scr);
    if (chosen && in_list.focus) focus_outline(k.g, k.m.at(d), k.scr, k.sc);
  }
  RectI rule = k.m.at(l.games_rule);
  rule.r = rule.l + design_px(1, k.sc);
  k.g.fill(rule, k.pc.screen_ink);
  uint64_t bytes = 0;
  for (const ClipFile& f : c.clips) bytes += f.bytes;
  RectI line{l.disk_lines.l, l.disk_lines.t, l.disk_lines.r, l.disk_lines.t + kLine};
  if (!c.clips.empty()) {
    label(k.g, std::to_wstring(c.clips.size()) + (c.clips.size() == 1 ? L" CLIP" : L" CLIPS"), k.m.at(line), k.scr, k.sc);
    line.t += kLine, line.b += kLine;
    label(k.g, size_of(bytes) + L" ON DISK", k.m.at(line), k.scr, k.sc);
  }
  k.push(kCtlOpenFolder, l.open_folder, L"OPEN FOLDER", k.scr);

  if (v.shown.cells == 0) {
    if (c.scanned) label(k.g, L"NO CLIPS YET", k.m.at(l.grid), k.scr, k.sc, TextStyle::Center);
    return;
  }
  label(k.g, c.warning.empty() ? L"NEWEST FIRST" : c.warning, k.m.at(l.grid_title), k.scr, k.sc);
  const int first = c.at.grid_top * kGridCols;
  label(k.g, std::to_wstring(first + 1) + L"-" + std::to_wstring(first + v.shown.cells), k.m.at(l.grid_range), k.scr, k.sc,
        TextStyle::Right);
  const State st = k.state(kCtlClipGrid), over = k.state(kCtlCellDelete);
  for (int i = 0; i < v.shown.cells; ++i) {
    const bool selected = first + i == c.at.sel, plays = i == c.playing_cell && c.playing;
    const bool on_delete = over.hover && over.hover_part == i, hover = on_delete || (st.hover && st.hover_part == i);
    paint_cell(k, l.cell[size_t(i)], kCellSlot + i,
               {*grid_clip(v, i), c.cell[size_t(i)].get(), selected, hover, selected && st.focus,
                selected && c.sure, on_delete ? 2 : hover || (selected && (st.focus || c.sure)) ? 1 : 0, plays ? c.playing.get() : nullptr, c.playing_ms});
  }
}

void paint_open(const PaintKit& k) {
  const View& v = k.v;
  const ClipsView& c = v.clips;
  const OpenClip& o = c.open;
  const Layout& l = v.layout;
  if (k.plates) {
    k.g.fill(k.m.at(kTopLine), k.pc.screen);
    k.g.fill(k.m.at(l.stage), k.pc.screen);
  } else {
    std::wstring line = when_of(o.file, c.now);
    if (o.known && o.facts.w)
      line += L"   " + std::to_wstring(std::min(o.facts.w, o.facts.h)) + L"P " + std::to_wstring(o.facts.fps);
    line += L"   " + size_of(o.file.bytes);
    label(k.g, c.warning.empty() ? line : c.warning, k.m.at(l.clip_line), k.scr, k.sc);
    if (o.picture) picture(k, kOpenSlot, l.video, *o.picture);
    if (!o.note.empty()) centred(k, o.note, l.video);
    k.g.frame(k.m.at(l.stage), k.pc.screen_ink, design_px(1, k.sc));
    const int64_t all = std::max<int64_t>(o.facts.ms, 1);
    const float share = float(double(std::clamp<int64_t>(o.at_ms, 0, all)) / double(all));
    label(k.g, clip_length(o.at_ms) + L" / " + clip_length(o.facts.ms), k.m.at(l.clip_time), k.scr, k.sc);
    const State st = k.state(kCtlSeek);
    fill_bar(k.g, k.m.at(l.seek), share, k.scr, k.sc);
    const int x = l.seek.l + int(std::lround(share * float(l.seek.w() - 2)));
    k.g.fill(k.m.at({x - 1, l.seek.t - 1, x + 2, l.seek.b + 1}), k.pc.screen);
    k.g.fill(k.m.at({x, l.seek.t - 1, x + 1, l.seek.b + 1}), k.pc.screen_ink);
    if (st.focus) focus_outline(k.g, k.m.at(l.seek), k.scr, k.sc);
  }
  k.push(kCtlClipFolder, l.clip_folder, L"FOLDER", k.scr);
  k.push(kCtlClipDelete, l.clip_delete, c.sure ? L"SURE?" : L"DELETE", k.scr);
  k.push(kCtlClipClose, l.clip_close, L"CLOSE", k.scr);
  k.push(kCtlPlay, l.play, o.playing ? L"PAUSE" : L"PLAY", k.scr);

  if (!k.plates) heading(k.g, L"SOUND TRACKS", k.m.at(l.tracks_head), k.win, k.sc);
  for (int i = 0; i < v.shown.tracks; ++i) {
    const TrackTick& t = o.ticks[size_t(i)];
    const RectI d = l.track[size_t(i)];
    k.check(kCtlTrack0 + i, {d.l, d.t, d.l + 16 + text_w(t.label.size()), d.b}, t.label, o.on[size_t(t.track)]);
    if (o.silent[size_t(t.track)]) k.text(L"SILENT", d, k.win, TextStyle::Right);
  }
  RectI under = l.track[size_t(std::min(v.shown.tracks, kTrackRows - 1))];
  under.b = under.t + kLine;
  if (v.shown.tracks > 1 && v.shown.tracks <= 7) {
    for (const wchar_t* s : {L"YOU HEAR THE TICKED", L"ONES WHILE IT PLAYS."}) {
      under.t += kLine / 2, under.b += kLine / 2;
      k.text(s, under, k.win);
      under.t += kLine / 2, under.b += kLine / 2;
    }
  } else if (o.known && o.ticks.empty()) {
    k.text(L"NO SOUND", l.track[0], k.win);
  }
}

}  // namespace

void show_clips(View& v) {
  ClipsView& c = v.clips;
  c.groups = clip_groups(c.clips);
  c.at = clamp_place(c.at, c.clips);
  c.members = clips_of(c.clips, c.groups[size_t(c.at.group)]);
  ClipsShown& s = v.shown;
  s.recent = std::clamp(int(c.clips.size()) - c.at.recent_top, 0, kRecentClips);
  s.groups = std::clamp(int(c.groups.size()) - c.at.group_top, 0, kGroupRows);
  s.cells = std::clamp(int(c.members.size()) - c.at.grid_top * kGridCols, 0, kGridCells);
  s.tracks = s.open ? std::min(int(c.open.ticks.size()), kTrackRows) : 0;
  relayout(v);
}

const ClipFile* recent_clip(const View& v, int row) {
  const size_t i = size_t(v.clips.at.recent_top + row);
  return row >= 0 && i < v.clips.clips.size() ? &v.clips.clips[i] : nullptr;
}

const ClipFile* grid_clip(const View& v, int cell) {
  const size_t i = size_t(v.clips.at.grid_top * kGridCols + cell);
  return cell >= 0 && i < v.clips.members.size() ? &v.clips.clips[v.clips.members[i]] : nullptr;
}

void paint_clips(const PaintKit& k) {
  if (k.v.page == Page::Clips && !k.v.shown.open) return paint_grid(k);
  paint_recent(k);
  if (k.v.page == Page::Clips) paint_open(k);
}

RectI clip_focus_rect(const View& v, int ctl) {
  const ClipPlace& at = v.clips.at;
  auto row = [](int i, int n) { return size_t(std::clamp(i, 0, n - 1)); };
  if (ctl == kCtlRecent) return v.layout.recent[row(at.recent_sel - at.recent_top, kRecentClips)].all;
  if (ctl == kCtlClipGroup) return v.layout.group[row(at.group - at.group_top, kGroupRows)];
  if (ctl == kCtlClipGrid) return v.layout.cell[row(at.sel - at.grid_top * kGridCols, kGridCells)].all;
  return {};
}

// A sky, a sun and hills, different for each `n`.
static ClipFrame sample_scene(int n, Size size) {
  struct Sky {
    uint32_t top, bottom, hill, ground;
  };
  constexpr Sky kSkies[] = {{0x2A3A78, 0xB08070, 0x202A34, 0x405840}, {0x70B0E8, 0xC8E0F0, 0x5A7078, 0x489038},
                            {0x0A0A18, 0x302048, 0x18142C, 0x282040}, {0xC87838, 0xF0C070, 0x7A4830, 0xA06838},
                            {0x8098B8, 0xE0B8C0, 0x606060, 0x507830}};
  const Sky& sky = kSkies[n % int(std::size(kSkies))];
  ClipFrame f{size.w, size.h, {}, 0, uint64_t(n) + 1};
  f.px.reserve(size_t(size.w) * size_t(size.h));
  for (int y = 0; y < size.h; ++y)
    for (int x = 0; x < size.w; ++x) {
      const float fx = float(x) / float(size.w), fy = float(y) / float(size.h);
      const float dx = (fx - 0.7f) * float(size.w) / float(size.h), dy = fy - 0.25f;
      uint32_t c = 0;
      for (int shift : {0, 8, 16}) {
        const float a = float(sky.top >> shift & 255), b = float(sky.bottom >> shift & 255);
        c |= uint32_t(a + (b - a) * fy) << shift;
      }
      if (dx * dx + dy * dy < 0.006f) c = 0xFFF0C8;
      if (fy > 0.55f + 0.12f * std::sin(fx * 7.0f + float(n))) c = sky.hill;
      if (fy > 0.80f + 0.03f * std::sin(fx * 5.0f)) c = sky.ground;
      f.px.push_back(c);
    }
  return f;
}

void sample_clips(View& v, float scale) {
  constexpr const wchar_t* kFolders[] = {L"Example Game One", L"Example Game One", L"", L"Example Game Two",
                                         L"Example Game Three and More"};
  ClipsView& c = v.clips;
  c.now = {2026, 12, 4, 31, 22, 0, 0, 0};
  SYSTEMTIME utc{};
  TzSpecificLocalTimeToSystemTime(nullptr, &c.now, &utc);
  FILETIME f{};
  SystemTimeToFileTime(&utc, &f);
  const uint64_t now = uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime;
  for (int i = 0; i < 46; ++i) {
    const std::wstring folder = kFolders[i % 5], name = i % 10 == 2 ? L"clip replay.mp4" : L"clip.mp4";
    c.clips.push_back({std::to_wstring(i), folder, name, uint64_t(12 + i * 37 % 420) * 1'000'000,
                       now - uint64_t(46 + i * i * 200) * 600'000'000});
  }
  const auto of = [](int i, Size size) {
    auto e = std::make_shared<ClipPictures::Entry>();
    e->facts = {(9 + i * 53 % 700) * 1000ll, 2560, 1440, 60, {L"Mix", L"Mic", L"Game", L"Discord", L"Browser", L"Other"}};
    e->picture = sample_scene(i, size);
    return e;
  };
  auto px = [&](int d) { return int(std::lround(float(d) * scale)); };
  for (int i = 0; i < kGridCells; ++i) {
    c.cell[size_t(i)] = of(i, {px(136), px(78)});
    if (i < kRecentClips) c.recent[size_t(i)] = c.cell[size_t(i)];
  }
  auto bad = std::make_shared<ClipPictures::Entry>();
  bad->hr = E_FAIL;
  c.cell[10] = bad;
  c.cell[11] = nullptr;
  c.at.sel = 5;
  c.playing_cell = 5;
  c.playing = std::make_shared<ClipFrame>(sample_scene(5, {px(136), px(78)}));
  c.playing_ms = 47000;
  c.open.file = c.clips[0];
  c.open.facts = c.cell[0]->facts;
  c.open.facts.ms = 42000;
  c.open.at_ms = 12000;
  c.open.known = c.open.playing = true;
  c.open.picture = std::make_shared<ClipFrame>(sample_scene(0, {px(602), px(338)}));
  c.open.ticks = track_ticks(c.open.facts.tracks);
  c.open.on.assign(c.open.facts.tracks.size(), true);
  c.open.silent.assign(c.open.facts.tracks.size(), false);
  c.open.on[3] = false;
  c.open.silent[5] = true;
}

}  // namespace javil::panel
