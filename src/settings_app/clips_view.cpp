#include "settings_app/clips_view.h"
#include "core/moments.h"

#include <algorithm>
#include <cmath>

#include "core/replay_logic.h"
#include "core/session_files.h"
#include "settings_app/panel_painter.h"
#include "settings_app/picture_cell.h"

namespace javil::panel {
namespace {

// Gfx::video_frame slots; the webcam's is 0, the screenshots' are 50 and up.
constexpr int kRecentSlot = 10, kCellSlot = 20, kOpenSlot = 40;
constexpr RectI kRecentGround{640, 58, 779, 452}, kTopLine{31, 58, 636, 84}, kLastGround{26, 59, 640, 451};

std::wstring size_of(uint64_t bytes) { return replay_size_text(std::max<uint64_t>(bytes, 1'000'000)); }

PictureCell clip_cell(const ClipFile& f, const ClipPictures::Entry* e, const SYSTEMTIME& now) {
  PictureCell p{e};
  p.top_left = when_of(f, now);
  if (e && e->facts.ms > 0) p.top_right = clip_length(e->facts.ms);
  p.left = clip_label(f);
  p.right = size_of(f.bytes);
  return p;
}

void paint_recent(const PaintKit& k) {
  const View& v = k.v;
  const Layout& l = v.layout;
  if (k.plates) return k.g.fill(k.m.at(kRecentGround), k.pc.screen);
  label(k.g, L"RECENT CLIPS", k.m.at(l.recent_head), k.scr, k.sc);
  const State st = k.state(kCtlRecent);
  for (int i = 0; i < v.shown.recent; ++i) {
    const ClipFile& c = *recent_clip(v, i);
    PictureCell p = clip_cell(c, v.clips.recent[size_t(i)].get(), v.clips.now);
    p.selected = v.shown.open && c.path == v.clips.open.file.path;
    p.hover = st.hover && st.hover_part == i;
    p.focus = st.focus && v.clips.at.recent_top + i == v.clips.at.recent_sel;
    paint_cell(k, l.recent[size_t(i)], kRecentSlot + i, p);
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
    group_row(k, l.group[size_t(i)], clip_group_label(g), g.count, c.at.group_top + i == c.at.group,
              in_list.hover && in_list.hover_part == i, in_list.focus);
  }
  RectI rule = k.m.at(l.games_rule);
  rule.r = rule.l + design_px(1, k.sc);
  k.g.fill(rule, k.pc.screen_ink);
  if (l.sessions_rule.w() > 0) {
    RectI over = k.m.at(l.sessions_rule);
    over.b = over.t + design_px(1, k.sc);
    k.g.fill(over, k.pc.screen_ink);
  }
  const bool sessions = c.groups[size_t(c.at.group)].kind == ClipKind::Session;
  const size_t clips = clip_count(c.clips), from = sessions ? clips : 0, to = sessions ? c.clips.size() : clips;
  uint64_t bytes = 0;
  for (size_t i = from; i < to; ++i) bytes += c.clips[i].bytes;
  RectI line{l.disk_lines.l, l.disk_lines.t, l.disk_lines.r, l.disk_lines.t + kLine};
  if (to > from) {
    label(k.g, std::to_wstring(to - from) + (sessions ? L" SESSION" : L" CLIP") + (to - from == 1 ? L"" : L"S"), k.m.at(line), k.scr, k.sc);
    line.t += kLine, line.b += kLine;
    label(k.g, sessions ? session_space_text(bytes, v.s.sessions_gb) : size_of(bytes) + L" ON DISK", k.m.at(line), k.scr, k.sc);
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
    PictureCell p = clip_cell(*grid_clip(v, i), c.cell[size_t(i)].get(), c.now);
    p.selected = selected;
    p.hover = hover;
    p.focus = selected && st.focus;
    p.sure = selected && c.sure;
    p.del = on_delete ? 2 : hover || (selected && (st.focus || c.sure)) ? 1 : 0;
    p.playing = plays ? c.playing.get() : nullptr;
    p.playing_ms = c.playing_ms;
    paint_cell(k, l.cell[size_t(i)], kCellSlot + i, p);
  }
}

// Two lines of text, or one.
using Lines = std::array<const wchar_t*, 2>;

Lines save_lines(const ClipsView& c) {
  const bool mine = c.save.clip == c.open.file.path;
  if (c.save.running) return mine ? Lines{L"YOU CAN CLOSE THIS", L"WHILE IT IS SAVED."} : Lines{L"ANOTHER CLIP IS BEING", L"SAVED."};
  if (mine && c.save.phase == kExportDone) return {L"SAVED AS A NEW CLIP."};
  if (mine && c.save.phase == kExportCancelled) return {L"CANCELLED. NOTHING WAS", L"SAVED."};
  if (mine && c.save.phase == kExportFailed) switch (c.save.failure) {
      case ExportFailure::NoSpace: return {L"NOT SAVED: THE DRIVE IS", L"FULL."};
      case ExportFailure::TooBig: return {L"NOT SAVED: OVER 20 MB.", L"TRIM IT SHORTER."};
      case ExportFailure::Gone: return {L"NOT SAVED: THE CLIP IS", L"GONE."};
      case ExportFailure::NoMedia: return {L"NOT SAVED: WINDOWS' MEDIA", L"FEATURE PACK IS MISSING."};
      default: return {L"NOT SAVED. JAVIL.LOG", L"SAYS WHY."};
    }
  return {L"THE ORIGINAL CLIP", L"IS NEVER CHANGED."};
}

void lines(const PaintKit& k, const Lines& s, const std::array<RectI, 2>& d) {
  for (size_t i = 0; i < 2; ++i)
    if (s[i]) k.text(s[i], d[i], k.win);
}

// Some of a group of segments: those from `first` on, in one row. `dead`: one that does nothing now.
void part_of(const PaintKit& k, int ctl, const std::vector<RectI>& d, const std::vector<std::wstring>& names, int chosen, int first, int dead = -1) {
  if (k.under(around(d), k.win)) return;
  State st = k.state(ctl);
  st.focus = false;  // round all of them instead
  st.hover_part = st.hover_part == dead ? -1 : st.hover_part - first;
  segments(k.g, placed(d, k.m), names, chosen - first, st, k.win, k.sc);
}

void paint_box(const PaintKit& k) {
  const OpenClip& o = k.v.clips.open;
  const RectI p = picture_rect(k.v, k.m), c = o.edits.crop;
  if (p.w() <= 0 || c.w() <= 0) return;
  auto x = [&](int v) { return p.l + int(std::lround(double(v) * p.w() / o.shape.size.w)); };
  auto y = [&](int v) { return p.t + int(std::lround(double(v) * p.h() / o.shape.size.h)); };
  const RectI b{x(c.l), y(c.t), x(c.r), y(c.b)};
  const Rgb dark{0, 0, 0}, light{255, 255, 255};
  for (RectI r : {RectI{p.l, p.t, p.r, b.t}, RectI{p.l, b.b, p.r, p.b}, RectI{p.l, b.t, b.l, b.b}, RectI{b.r, b.t, p.r, b.b}})
    k.g.shade(r, dark, 0.7f);
  const int u = design_px(1, k.sc), half = design_px(3, k.sc);
  k.g.frame({b.l - u, b.t - u, b.r + u, b.b + u}, dark, u);
  k.g.frame(b, light, u);
  for (int cx : {b.l + half, b.r - half})
    for (int cy : {b.t + half, b.b - half}) {
      const RectI r{cx - half, cy - half, cx + half, cy + half};
      k.g.fill(r, light);
      k.g.frame(r, dark, u);
    }
  if (k.state(kCtlCropBox).focus) focus_outline(k.g, b, {dark, light}, k.sc);
}

// The marked moments: a cross each, and the one the clip is at inverted.
void paint_moments(const PaintKit& k) {
  constexpr const wchar_t* kSmallCross[] = {L"..##..", L"..##..", L"######", L"######", L"..##..", L"..##..", L"..##..", L"..##..", L"..##.."};
  const OpenClip& o = k.v.clips.open;
  const int now = moment_at(o.facts.moments, o.at_ms), u = design_px(1, k.sc);
  for (size_t i = 0; i < o.facts.moments.size(); ++i) {
    const bool on = int(i) == now;
    const RectI r = moment_cross(k.v.layout, bar_share(o.bar, o.facts.moments[i]));
    if (r.w() == 0) continue;
    k.g.fill(k.m.at(r), on ? k.pc.screen_ink : k.pc.screen);
    k.g.frame(k.m.at(r), k.pc.screen_ink, u);
    const int l = (r.l + r.r) / 2 - 3, t = (r.t + r.b) / 2 - 4;
    for (int y = 0; y < int(std::size(kSmallCross)); ++y)
      for (int x = 0; x < 6; ++x)
        if (kSmallCross[y][x] == L'#') k.g.fill(k.m.at({l + x, t + y, l + x + 1, t + y + 1}), on ? k.pc.screen : k.pc.screen_ink);
  }
}

void paint_bar(const PaintKit& k) {
  const View& v = k.v;
  const OpenClip& o = v.clips.open;
  const RectI d = v.layout.seek;
  const int u = design_px(1, k.sc);
  const auto x = [&](int64_t ms) { return d.l + int(std::lround(std::clamp(bar_share(o.bar, ms), 0.0f, 1.0f) * float(d.w()))); };
  k.g.fill(k.m.at(d), k.pc.screen);
  k.g.frame(k.m.at(d), k.pc.screen_ink, u);
  const RectI in{d.l + 2, d.t + 2, d.r - 2, d.b - 2};
  k.g.dither_cover(k.m.at(in), k.pc.screen_ink, 0.125f, u);
  if (v.shown.edits) {
    const RectI kept{std::max(in.l, x(o.edits.trim.from)), in.t, std::min(in.r, x(o.edits.trim.to)), in.b};
    if (kept.w() > 0) {
      k.g.fill(k.m.at(kept), k.pc.screen);
      k.g.dither_cover(k.m.at(kept), k.pc.screen_ink, 0.75f, u);
    }
  }
  paint_moments(k);
  if (const float share = bar_share(o.bar, o.at_ms); share >= 0 && share <= 1) {
    const int at = std::clamp(x(o.at_ms), d.l, d.r - 1);
    k.g.fill(k.m.at({at - 1, d.t - 2, at + 2, d.b + 2}), k.pc.screen);
    k.g.fill(k.m.at({at, d.t - 2, at + 1, d.b + 2}), k.pc.screen_ink);
  }
  if (bar_zooms(o.facts.ms)) {
    k.g.dither_cover(k.m.at(bar_strip(v.layout)), k.pc.screen_ink, 0.5f, u);
    k.g.fill(k.m.at(bar_strip_part(v.layout, o.bar, o.facts.ms)), k.pc.screen_ink);
  }
  if (k.state(kCtlSeek).focus) focus_outline(k.g, k.m.at(d), k.scr, k.sc);
  if (!v.shown.edits) return;
  for (bool end : {false, true}) {
    const RectI h = trim_handle(v.layout, end ? v.shown.to : v.shown.from, end);
    if (h.w() == 0) continue;
    const State st = k.state(end ? kCtlTrimTo : kCtlTrimFrom);
    k.g.fill(k.m.at(h), k.pc.screen_ink);
    k.g.frame(k.m.at(h), k.pc.screen, u);
    if (!st.hover) k.g.fill(k.m.at({h.l + 2, h.t + 5, h.l + 4, h.b - 5}), k.pc.screen);
    if (st.focus) focus_outline(k.g, k.m.at(h), k.scr, k.sc);
  }
}

void paint_save(const PaintKit& k, Ink ink, std::wstring_view undo);

void paint_tools(const PaintKit& k) {
  const View& v = k.v;
  const ClipsView& c = v.clips;
  const OpenClip& o = c.open;
  const ClipEdits& e = o.edits;
  const Layout& l = v.layout;
  if (!k.plates) {
    heading(k.g, L"CROP", k.m.at(l.crop_head), k.win, k.sc);
    heading(k.g, L"COMPRESS", k.m.at(l.size_head), k.win, k.sc);
    heading(k.g, L"SAVE", k.m.at(l.save_head), k.win, k.sc);
  }
  if (!v.shown.edits) return;
  const SaveTarget t = edit_target(e, o.shape);
  const Size kept = kept_size(e, o.shape);
  const auto pixels = [](Size s) { return std::to_wstring(s.w) + L" x " + std::to_wstring(s.h); };

  const int shape = int(e.shape);
  part_of(k, kCtlCrop, {l.crop.begin(), l.crop.begin() + 3}, {L"OFF", L"16:9", L"9:16"}, shape, 0);
  part_of(k, kCtlCrop, {l.crop.begin() + 3, l.crop.end()}, {L"1:1", L"4:3", L"FREE"}, shape, 3);
  if (!k.plates && k.state(kCtlCrop).focus) focus_outline(k.g, k.m.at(focus_rect(v, kCtlCrop)), k.win, k.sc);
  k.row(L"PICTURE", pixels(kept), l.crop_size, k.win);
  lines(k, e.shape == CropShape::Off    ? Lines{L"PICK A SHAPE TO CUT", L"THE PICTURE TO."}
           : e.shape == CropShape::Free ? Lines{L"DRAG THE BOX, OR ITS", L"CORNERS TO RESHAPE IT."}
                                        : Lines{L"DRAG THE BOX ON THE", L"PICTURE TO MOVE IT."},
        l.crop_text);

  const SizeRange range = edit_range(e, o.shape);
  const bool fits = share_fits(o), choice = range.lo < range.hi;
  part_of(k, kCtlSaveAs, {l.save_as.begin(), l.save_as.begin() + 2}, {L"ORIGINAL", L"CUSTOM"}, int(e.size), 0, choice ? -1 : 1);
  part_of(k, kCtlSaveAs, {l.save_as[2]}, {L"UNDER 20 MB"}, int(e.size), 2, fits ? -1 : 2);
  if (!fits) k.grey(l.save_as[2]);
  if (!choice) k.grey(l.save_as[1]);
  if (!k.plates && k.state(kCtlSaveAs).focus) focus_outline(k.g, k.m.at(focus_rect(v, kCtlSaveAs)), k.win, k.sc);
  k.row(L"SIZE", save_size_text(t.bytes), l.size_bytes, k.win);
  const auto unit = [](uint64_t b) { return int(b / 100'000); };
  k.slide(kCtlSaveBytes, l.size_slider, unit(std::clamp(t.bytes, range.lo, range.hi)), unit(range.lo), unit(range.hi));
  if (!choice) k.grey(l.size_slider);
  k.row(L"PICTURE", pixels(t.size), l.size_picture, k.win);
  const std::wstring longest = L"TRIM TO " + clip_length(share_longest_ms(sound_plan(e.on.size(), e.on, false).count())) + L" FOR IT.";
  lines(k, !fits                          ? Lines{L"TOO LONG FOR 20 MB.", longest.c_str()}
           : e.size == SaveSize::Original ? Lines{L"AS GOOD AS THE CLIP."}
           : t.poor                       ? Lines{L"LONG CLIP: TRIM IT FOR", L"A BETTER PICTURE."}
           : e.size == SaveSize::Share    ? Lines{L"FITS DISCORD WITHOUT", L"NITRO."}
                                          : Lines{L"A SMALLER FILE SHOWS", L"LESS DETAIL."},
        l.size_text);

  size_t ticked = 0;
  for (const TrackTick& tick : o.ticks) ticked += e.on[size_t(tick.track)];
  k.row(L"LENGTH", clip_length(kept_ms(e)), l.save_length, k.win);
  k.row(L"TRACKS", o.ticks.empty() ? L"NONE" : std::to_wstring(ticked) + L" OF " + std::to_wstring(o.ticks.size()), l.save_tracks, k.win);
  k.row(L"SIZE", save_size_text(t.bytes), l.save_size, k.win);
  paint_save(k, k.win, L"UNDO ALL CHANGES");
  lines(k, save_lines(c), l.save_text);
}

// SAVE NEW CLIP, or how far it is, and the button that undoes or cancels.
void paint_save(const PaintKit& k, Ink ink, std::wstring_view undo) {
  const ClipsView& c = k.v.clips;
  const Layout& l = k.v.layout;
  if (c.save.running) {
    if (!k.under(l.save_clip, ink)) {
      fill_bar(k.g, k.m.at(l.save_clip), float(c.save.permille) / 1000.0f, ink, k.sc);
      const std::wstring s = L"SAVING " + std::to_wstring(c.save.permille / 10) + L"%";
      const int w = text_w(s.size()) + 6, x = (l.save_clip.l + l.save_clip.r - w) / 2, y = (l.save_clip.t + l.save_clip.b - kLine) / 2;
      k.g.fill(k.m.at({x, y, x + w, y + kLine}), ink.ground);
      label(k.g, s, k.m.at({x, y, x + w, y + kLine}), ink, k.sc, TextStyle::Center);
      if (k.state(kCtlSaveClip).focus) focus_outline(k.g, k.m.at(l.save_clip), ink, k.sc);
    }
    k.push(kCtlSaveUndo, l.save_undo, L"CANCEL", ink);
  } else {
    const bool can = can_save(c);
    if (!k.under(l.save_clip, ink)) {  // solid, as what this is all for
      const State st = k.state(kCtlSaveClip);
      button(k.g, k.m.at(l.save_clip), L"SAVE NEW CLIP", {can && !st.hover, st.focus, -1}, ink, k.sc);
    }
    if (!can) k.grey(l.save_clip, ink);
    const bool changed = anything_changed(c.open.edits, c.open.shape);
    if (!k.under(l.save_undo, ink)) {
      const State st = k.state(kCtlSaveUndo);
      button(k.g, k.m.at(l.save_undo), undo, {changed && st.hover, st.focus, -1}, ink, k.sc);
    }
    if (!changed) k.grey(l.save_undo, ink);
  }
}

// On the picture's corner: two arrows that point apart, or at each other where the clip is large already.
void paint_larger(const PaintKit& k) {
  constexpr const wchar_t *kApart[] = {L"........#####", L"...........##", L"..........#.#", L".........#..#", L"........#...#", L"", L"", L"",
                                       L"#...#........", L"#..#.........", L"#.#..........", L"##...........", L"#####........"},
                          *kTogether[] = {L"........#...#", L"........#..#.", L"........#.#..", L"........##...", L"........#####", L"", L"", L"",
                                          L"#####........", L"...##........", L"..#.#........", L".#..#........", L"#...#........"};
  const State st = k.state(kCtlClipLarger);
  const RectI d = k.v.layout.clip_larger;
  button(k.g, k.m.at(d), L"", st, k.scr, k.sc);
  const wchar_t* const* rows = k.v.shown.large ? kTogether : kApart;
  for (int y = 0; y < 13; ++y)
    for (int x = 0; rows[y][x]; ++x)
      if (rows[y][x] == L'#') k.g.fill(k.m.at({d.l + 5 + x, d.t + 5 + y, d.l + 6 + x, d.t + 6 + y}), st.hover ? k.pc.screen : k.pc.screen_ink);
}

// The picture, the bar under it and what the trim keeps.
void paint_player(const PaintKit& k) {
  const View& v = k.v;
  const OpenClip& o = v.clips.open;
  const Layout& l = v.layout;
  if (o.picture) picture(k, kOpenSlot, l.video, *o.picture);
  if (v.shown.crop && o.picture) paint_box(k);
  if (!o.note.empty()) centred(k, o.note, l.video);
  paint_larger(k);
  k.g.frame(k.m.at(l.stage), k.pc.screen_ink, design_px(1, k.sc));
  std::wstring at = clip_length(o.at_ms) + L" / " + clip_length(o.facts.ms);
  if (text_w(at.size()) > l.clip_time.w()) at = clip_length(o.at_ms);  // an hour or more
  label(k.g, at, k.m.at(l.clip_time), k.scr, k.sc);
  paint_bar(k);
  if (v.shown.edits) label(k.g, L"KEEPS " + clip_length(kept_ms(o.edits)), k.m.at(l.keeps), k.scr, k.sc);
}

// The top line: a question or an outcome first, else which clip it is and how big the new one gets.
std::wstring last_line(const View& v) {
  const ClipsView& c = v.clips;
  const OpenClip& o = c.open;
  if (!c.warning.empty()) return c.warning;
  const bool mine = c.save.clip == o.file.path;
  if (c.save.running ? !mine : mine && c.save.phase != kExportStarting) {
    const Lines s = save_lines(c);
    return s[1] ? std::wstring(s[0]) + L" " + s[1] : s[0];
  }
  if (v.saved_visible) return L"SETTINGS SAVED";
  const bool newest = !c.clips.empty() && c.clips.front().path == o.file.path;
  std::wstring line = (o.file.session ? L"SESSION   " : newest ? L"LAST CLIP   " : L"CLIP   ") + when_of(o.file, c.now) + L"   ";
  if (!v.shown.edits || !anything_changed(o.edits, o.shape)) return line + size_of(o.file.bytes);
  const SaveTarget t = edit_target(o.edits, o.shape);
  return t.refused ? L"TOO LONG FOR 20 MB. TRIM IT SHORTER." : line + L"NEW " + save_size_text(t.bytes);
}

// The eye: hides the clip and shows the picture and its buttons again.
void paint_eye(const PaintKit& k, RectI d) {
  constexpr const wchar_t* kEye[] = {L"....######....", L"..##......##..", L".#....##....#.", L"#....####....#",
                                     L".#....##....#.", L"..##......##..", L"....######...."};
  State st = k.state(kCtlClipClose);
  st.hover = st.hover || k.v.clips.leaving;
  button(k.g, k.m.at(d), L"", st, k.scr, k.sc);
  const int x = (d.l + d.r) / 2 - 7, y = (d.t + d.b) / 2 - 3;
  for (int j = 0; j < int(std::size(kEye)); ++j)
    for (int i = 0; i < 14; ++i)
      if (kEye[j][i] == L'#') k.g.fill(k.m.at({x + i, y + j, x + i + 1, y + j + 1}), st.hover ? k.pc.screen : k.pc.screen_ink);
}

// The last clip in the picture's place, with its tools in one row under it.
void paint_last(const PaintKit& k) {
  const View& v = k.v;
  const ClipsView& c = v.clips;
  const OpenClip& o = c.open;
  const Layout& l = v.layout;
  if (k.plates) return k.g.fill(k.m.at(kLastGround), k.pc.screen);
  const int room = v.shown.custom ? l.size_slider.l - 8 - l.clip_line.l : l.clip_line.w();
  label(k.g, device_label(last_line(v), size_t(room / text_w(1))), k.m.at(l.clip_line), k.scr, k.sc);
  k.push(kCtlClipDelete, l.clip_delete, c.sure ? L"SURE?" : L"DELETE", k.scr);
  paint_eye(k, l.clip_close);
  paint_player(k);
  k.push(kCtlPlay, l.play, o.playing ? L"PAUSE" : L"PLAY", k.scr);
  if (!v.shown.edits) return;

  const ClipEdits& e = o.edits;
  if (v.shown.custom) {
    const SizeRange r = edit_range(e, o.shape);
    const auto unit = [](uint64_t b) { return int(b / 100'000); };
    slider(k.g, k.m.at(l.size_slider), unit(std::clamp(edit_target(e, o.shape).bytes, r.lo, r.hi)), unit(r.lo), unit(r.hi), k.state(kCtlSaveBytes),
           k.scr, k.sc);
  }
  label(k.g, L"CROP", k.m.at(l.last_crop_label), k.scr, k.sc);
  label(k.g, L"SIZE", k.m.at(l.last_size_label), k.scr, k.sc);
  const auto step = [&](int ctl, const StepperRects& d, const std::wstring& name) {
    stepper(k.g, k.m.at(d.prev), k.m.at(d.name), k.m.at(d.next), name, k.state(ctl), k.scr, k.sc);
  };
  step(kCtlLastCrop, l.last_crop, crop_names()[size_t(e.shape)]);
  step(kCtlLastSize, l.last_size, size_names()[size_t(e.size)]);
  size_t ticked = 0;
  for (const TrackTick& t : o.ticks) ticked += e.on[size_t(t.track)];
  k.push(kCtlLastSound, l.last_sound, o.ticks.empty() ? L"NO SOUND" : L"SOUND " + std::to_wstring(ticked) + L"/" + std::to_wstring(o.ticks.size()), k.scr);
  if (o.ticks.empty()) k.grey(l.last_sound, k.scr);
  paint_save(k, k.scr, L"UNDO");
}

// The clip alone, in a window as large as the monitor.
void paint_large(const PaintKit& k) {
  const View& v = k.v;
  const ClipsView& c = v.clips;
  const Layout& l = v.layout;
  if (k.plates) return;
  label(k.g, device_label(last_line(v), size_t(l.clip_line.w() / text_w(1))), k.m.at(l.clip_line), k.scr, k.sc);
  k.push(kCtlClipCopy, l.clip_copy, L"COPY", k.scr);
  k.push(kCtlClipFolder, l.clip_folder, L"FOLDER", k.scr);
  k.push(kCtlClipDelete, l.clip_delete, c.sure ? L"SURE?" : L"DELETE", k.scr);
  k.push(kCtlClipClose, l.clip_close, c.leaving ? L"SURE?" : L"CLOSE", k.scr);
  paint_player(k);
  k.push(kCtlPlay, l.play, c.open.playing ? L"PAUSE" : L"PLAY", k.scr);
  if (v.shown.edits) paint_save(k, k.scr, L"UNDO");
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
    if (o.file.session)
      line += L"   " + device_label(clip_group_label({ClipKind::Game, o.file.folder}), 24);
    else if (o.known && o.facts.w)
      line += L"   " + std::to_wstring(std::min(o.facts.w, o.facts.h)) + L"P " + std::to_wstring(o.facts.fps);
    line += L"   " + size_of(o.file.bytes);
    label(k.g, c.warning.empty() ? line : c.warning, k.m.at(l.clip_line), k.scr, k.sc);
    paint_player(k);
  }
  k.push(kCtlClipCopy, l.clip_copy, L"COPY", k.scr);
  k.push(kCtlClipFolder, l.clip_folder, L"FOLDER", k.scr);
  k.push(kCtlClipDelete, l.clip_delete, c.sure ? L"SURE?" : L"DELETE", k.scr);
  k.push(kCtlClipClose, l.clip_close, c.leaving ? L"SURE?" : L"CLOSE", k.scr);
  k.push(kCtlPlay, l.play, o.playing ? L"PAUSE" : L"PLAY", k.scr);

  if (!k.plates) heading(k.g, L"SOUND TRACKS", k.m.at(l.tracks_head), k.win, k.sc);
  for (int i = 0; i < v.shown.tracks; ++i) {
    const TrackTick& t = o.ticks[size_t(i)];
    const RectI d = l.track[size_t(i)];
    k.check(kCtlTrack0 + i, {d.l, d.t, d.l + 16 + text_w(t.label.size()), d.b}, t.label, o.edits.on[size_t(t.track)]);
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
  paint_tools(k);
}

}  // namespace

void show_clips(View& v) {
  ClipsView& c = v.clips;
  c.groups = clip_groups(c.clips);
  c.at = clamp_place(c.at, c.clips);
  c.members = clips_of(c.clips, c.groups[size_t(c.at.group)]);
  ClipsShown& s = v.shown;
  s.recent = std::clamp(int(clip_count(c.clips)) - c.at.recent_top, 0, kRecentClips);
  s.groups = std::clamp(int(c.groups.size()) - c.at.group_top, 0, kGroupRows);
  s.cells = std::clamp(int(c.members.size()) - c.at.grid_top * kGridCols, 0, kGridCells);
  s.tracks = s.open ? std::min(int(c.open.ticks.size()), kTrackRows) : 0;
  const OpenClip& o = c.open;
  s.edits = s.open && o.known && o.facts.w > 0;
  s.crop = s.edits && o.edits.shape != CropShape::Off;
  s.strip = s.open && o.bar.to - o.bar.from < o.facts.ms;
  s.from = s.edits ? bar_share(o.bar, o.edits.trim.from) : 0;
  s.custom = s.edits && o.edits.size == SaveSize::Custom;
  s.to = s.edits ? bar_share(o.bar, o.edits.trim.to) : 1;
  relayout(v);
}

std::vector<std::wstring> crop_names() { return {L"OFF", L"16:9", L"9:16", L"1:1", L"4:3", L"FREE"}; }
std::vector<std::wstring> size_names() { return {L"ORIGINAL", L"CUSTOM", L"UNDER 20 MB"}; }

std::vector<std::wstring> sound_rows(const OpenClip& o) {
  std::vector<std::wstring> v;
  for (const TrackTick& t : o.ticks)
    v.push_back((o.edits.on[size_t(t.track)] ? L"[x] " : L"[ ] ") + t.label + (o.silent[size_t(t.track)] ? L" (SILENT)" : L""));
  return v;
}

bool share_fits(const OpenClip& o) {
  ClipEdits e = o.edits;
  e.size = SaveSize::Share;
  return !edit_target(e, o.shape).refused;
}

bool can_save(const ClipsView& c) {
  const OpenClip& o = c.open;
  return o.known && o.facts.w > 0 && !c.save.running && anything_changed(o.edits, o.shape) && !edit_target(o.edits, o.shape).refused;
}

RectI picture_rect(const View& v, const Metrics& m) {
  const OpenClip& o = v.clips.open;
  return o.picture ? fitted(m.at(v.layout.video), o.picture->w, o.picture->h) : RectI{};
}

const ClipFile* recent_clip(const View& v, int row) {
  const size_t i = size_t(v.clips.at.recent_top + row);
  return row >= 0 && i < clip_count(v.clips.clips) ? &v.clips.clips[i] : nullptr;
}

const ClipFile* grid_clip(const View& v, int cell) {
  const size_t i = size_t(v.clips.at.grid_top * kGridCols + cell);
  return cell >= 0 && i < v.clips.members.size() ? &v.clips.clips[v.clips.members[i]] : nullptr;
}

void paint_clips(const PaintKit& k) {
  if (k.v.page == Page::Shots) return;
  if (k.v.page == Page::Clips && !k.v.shown.open) return paint_grid(k);
  if (k.v.shown.large) return paint_large(k);
  paint_recent(k);
  if (k.v.page == Page::Clips) paint_open(k);
  else if (k.v.shown.open) paint_last(k);
}

RectI clip_focus_rect(const View& v, int ctl) {
  const ClipPlace& at = v.clips.at;
  auto row = [](int i, int n) { return size_t(std::clamp(i, 0, n - 1)); };
  if (ctl == kCtlRecent) return v.layout.recent[row(at.recent_sel - at.recent_top, kRecentClips)].all;
  if (ctl == kCtlClipGroup) return v.layout.group[row(at.group - at.group_top, kGroupRows)];
  if (ctl == kCtlClipGrid) return v.layout.cell[row(at.sel - at.grid_top * kGridCols, kGridCells)].all;
  return {};
}

// A gradient from the top left to the bottom right, in other colours for each `n`.
ClipFrame sample_scene(int n, Size size) {
  struct Blend {
    uint32_t from, to;
  };
  constexpr Blend kBlends[] = {
      {0x5B1FA8, 0xFF5C8A}, {0x00796B, 0xB8F060}, {0xB3123F, 0xFFB03A}, {0x0A3D91, 0x35E0D8}, {0x3A3F55, 0xD9C7F0}};
  const Blend& blend = kBlends[n % int(std::size(kBlends))];
  ClipFrame f{size.w, size.h, {}, 0, uint64_t(n) + 1};
  f.px.reserve(size_t(size.w) * size_t(size.h));
  for (int y = 0; y < size.h; ++y)
    for (int x = 0; x < size.w; ++x) {
      const float t = (float(x) / float(size.w) + float(y) / float(size.h)) / 2;
      uint32_t c = 0;
      for (int shift : {0, 8, 16}) {
        const float a = float(blend.from >> shift & 255), b = float(blend.to >> shift & 255);
        c |= uint32_t(a + (b - a) * t) << shift;
      }
      f.px.push_back(c);
    }
  return f;
}

void sample_clips(View& v, float scale) {
  constexpr const wchar_t* kFolders[] = {L"Example Game One", L"Example Game One", L"", L"Example Game Two",
                                         L"Example Game Three and More"};
  ClipsView& c = v.clips;
  c.free_bytes = 48ull << 30;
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
    e->facts = {(9 + i * 53 % 700) * 1000ll, 2560, 1440, 60, {}, {L"Mix", L"Mic", L"Game", L"Discord", L"Browser", L"Other"}};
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
  c.open.bar = {0, 42000};
  c.open.facts.moments = {9500, 19400, 31800};
  c.open.at_ms = 12000;
  c.open.known = c.open.playing = true;
  c.open.picture = std::make_shared<ClipFrame>(sample_scene(0, {px(602), px(338)}));
  c.open.ticks = track_ticks(c.open.facts.tracks);
  c.open.shape = {{2560, 1440}, 60, 42000, 118'000'000, 6};
  c.open.edits = no_edits(c.open.shape);
  c.open.silent.assign(c.open.facts.tracks.size(), false);
  c.open.file.bytes = c.open.shape.bytes;
  c.open.edits.on[3] = false;
  c.open.edits.trim = {6500, 35500};
  c.open.edits.shape = CropShape::Tall;
  c.open.edits.crop = crop_start(CropShape::Tall, c.open.shape.size);
  c.open.edits.size = SaveSize::Share;
  c.open.silent[5] = true;
}

void sample_sessions(View& v) {
  constexpr struct {
    const wchar_t* game;
    int megabytes, minutes_ago, seconds;
  } kSessions[] = {{L"Example Game One", 19'000, 238, 9667},          {L"Example Game Two", 6'200, 1600, 3130},
                   {L"Example Game Three and More", 2'400, 3100, 1231}, {L"Example Game Two", 1'800, 4500, 895},
                   {L"Example Game One", 860, 5900, 432},             {L"Example Game Three and More", 720, 7300, 363}};
  ClipsView& c = v.clips;
  const uint64_t now = c.clips[0].written;
  for (size_t i = 0; i < std::size(kSessions); ++i) {
    const auto& s = kSessions[i];
    c.clips.push_back({L"s" + std::to_wstring(i), s.game, L"session.mp4", uint64_t(s.megabytes) * 1'000'000,
                       now - uint64_t(s.minutes_ago) * 600'000'000, true});
    auto e = std::make_shared<ClipPictures::Entry>(*c.cell[i]);
    e->facts.ms = s.seconds * 1000ll;
    c.cell[i] = e;
  }
  c.at.group = int(clip_groups(c.clips).size()) - 1;
  c.at.sel = 0;
  c.playing_cell = -1;
  OpenClip& o = c.open;
  o.file = c.clips[clip_count(c.clips)];
  o.facts.ms = o.shape.ms = 9667'000;
  o.shape.bytes = o.file.bytes;
  o.facts.moments.clear();
  for (const int at : {610, 1480, 1495, 4358, 4369, 4381, 7800, 9000}) o.facts.moments.push_back(at * 1000ll);
  o.at_ms = 4'360'000;
  o.edits = no_edits(o.shape);
  o.edits.trim = {4'356'000, 4'385'000};
  o.edits.shape = CropShape::Tall;
  o.edits.crop = crop_start(CropShape::Tall, o.shape.size);
  o.edits.size = SaveSize::Share;
  o.bar = {4'350'500, 4'391'000};
  o.silent.assign(o.silent.size(), false);
}

}  // namespace javil::panel
