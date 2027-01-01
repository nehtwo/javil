#include "settings_app/shots_view.h"

#include <algorithm>
#include <cmath>

#include "settings_app/panel_painter.h"
#include "settings_app/picture_cell.h"

namespace javil::panel {
namespace {

constexpr int kCellSlot = 50, kOpenSlot = 70;  // Gfx::video_frame's

std::wstring pixels_of(const ClipPictures::Entry* e) {
  return e && e->facts.w ? std::to_wstring(e->facts.w) + L" X " + std::to_wstring(e->facts.h) : L"";
}

void paint_open(const PaintKit& k) {
  const ShotsView& c = k.v.shots;
  const Layout& l = k.v.layout;
  std::wstring line = when_of(c.open, c.now);
  if (is_gif(c.open)) line += L"   GIF";
  if (const std::wstring px = pixels_of(c.large.get()); !px.empty()) line += L"   " + px;
  line += L"   " + shot_size_text(c.open.bytes);
  label(k.g, c.warning.empty() ? line : c.warning, k.m.at(l.shot_line), k.scr, k.sc);
  k.push(kCtlShotCopy, l.shot_copy, L"COPY", k.scr);
  k.push(kCtlShotFolder, l.shot_folder, L"FOLDER", k.scr);
  k.push(kCtlShotDelete, l.shot_delete, c.sure ? L"SURE?" : L"DELETE", k.scr);
  k.push(kCtlShotClose, l.shot_close, L"CLOSE", k.scr);
  if (c.playing) picture(k, kOpenSlot, l.shot, *c.playing, false);
  else if (c.large && c.large->picture.w) picture(k, kOpenSlot, l.shot, c.large->picture, false);
  else if (c.large) centred(k, L"CANNOT OPEN", l.shot);
}

void paint_grid(const PaintKit& k) {
  const View& v = k.v;
  const ShotsView& c = v.shots;
  const Layout& l = v.layout;
  heading(k.g, L"SHOW", k.m.at(l.games_list_head), k.scr, k.sc);
  constexpr const wchar_t* kGroups[] = {L"ALL", L"SCREENSHOTS", L"GIFS"};
  const State in_list = k.state(kCtlShotGroup);
  for (int i = 0; i < 3; ++i)
    group_row(k, l.group[size_t(i)], kGroups[i], int(shots_of(c.files, ShotGroup(i)).size()), i == int(c.at.group),
              in_list.hover && in_list.hover_part == i, in_list.focus);
  RectI rule = k.m.at(l.games_rule);
  rule.r = rule.l + design_px(1, k.sc);
  k.g.fill(rule, k.pc.screen_ink);
  tick(k.g, k.m.at(l.keep_copied), L"KEEP COPIED ONES", v.s.keep_copied_shots, k.state(kCtlKeepCopied), k.scr, k.sc);
  if (!c.files.empty()) {
    uint64_t bytes = 0;
    for (const ClipFile& f : c.files) bytes += f.bytes;
    RectI line{l.disk_lines.l, l.disk_lines.t, l.disk_lines.r, l.disk_lines.t + kLine};
    label(k.g, std::to_wstring(c.files.size()) + (c.files.size() == 1 ? L" PICTURE" : L" PICTURES"), k.m.at(line), k.scr, k.sc);
    line.t += kLine, line.b += kLine;
    label(k.g, shot_size_text(bytes) + L" ON DISK", k.m.at(line), k.scr, k.sc);
  }
  k.push(kCtlShotsFolder, l.open_folder, L"OPEN FOLDER", k.scr);

  if (v.shown.shots == 0) {
    if (!c.scanned) return;
    const int mid = (l.grid.t + l.grid.b) / 2;
    RectI line{l.grid.l, mid - kLine, l.grid.r, mid};
    label(k.g, c.at.group == ShotGroup::Gifs ? L"NO GIFS YET" : L"NO SCREENSHOTS YET", k.m.at(line), k.scr, k.sc, TextStyle::Center);
    line.t += kLine, line.b += kLine;
    if (!v.s.keep_copied_shots) label(k.g, L"COPIED ONES ARE NOT KEPT", k.m.at(line), k.scr, k.sc, TextStyle::Center);
    if (!c.warning.empty()) label(k.g, c.warning, k.m.at(l.grid_title), k.scr, k.sc);
    return;
  }
  label(k.g, c.warning.empty() ? L"NEWEST FIRST" : c.warning, k.m.at(l.grid_title), k.scr, k.sc);
  const int first = c.at.top * kGridCols;
  label(k.g, std::to_wstring(first + 1) + L"-" + std::to_wstring(first + v.shown.shots), k.m.at(l.grid_range), k.scr, k.sc,
        TextStyle::Right);
  const State st = k.state(kCtlShotGrid), over = k.state(kCtlShotCellDelete);
  for (int i = 0; i < v.shown.shots; ++i) {
    const ClipFile& f = *grid_shot(v, i);
    const bool on_delete = over.hover && over.hover_part == i;
    PictureCell p{c.cell[size_t(i)].get()};
    p.enlarge = false;
    p.top_left = when_of(f, c.now);
    p.left = is_gif(f) ? L"GIF" : pixels_of(p.entry);
    p.right = shot_size_text(f.bytes);
    p.selected = first + i == c.at.sel;
    p.hover = on_delete || (st.hover && st.hover_part == i);
    p.focus = p.selected && st.focus;
    p.sure = p.selected && c.sure;
    p.del = on_delete ? 2 : p.hover || (p.selected && (st.focus || c.sure)) ? 1 : 0;
    paint_cell(k, l.cell[size_t(i)], kCellSlot + i, p);
  }
}

}  // namespace

void show_shots(View& v) {
  ShotsView& c = v.shots;
  c.at = clamp_shots(c.at, c.files);
  c.members = shots_of(c.files, c.at.group);
  v.shown.shots = std::clamp(int(c.members.size()) - c.at.top * kGridCols, 0, kGridCells);
  relayout(v);
}

const ClipFile* grid_shot(const View& v, int cell) {
  const size_t i = size_t(v.shots.at.top * kGridCols + cell);
  return cell >= 0 && i < v.shots.members.size() ? &v.shots.files[v.shots.members[i]] : nullptr;
}

void paint_shots(const PaintKit& k) {
  if (k.v.page != Page::Shots || k.plates) return;  // the ground under it is plain
  if (k.v.shown.shot) paint_open(k);
  else paint_grid(k);
}

RectI shot_focus_rect(const View& v, int ctl) {
  const ShotPlace& at = v.shots.at;
  if (ctl == kCtlShotGroup) return v.layout.group[size_t(at.group)];
  if (ctl == kCtlShotGrid) return v.layout.cell[size_t(std::clamp(at.sel - at.top * kGridCols, 0, kGridCells - 1))].all;
  return {};
}

void sample_shots(View& v, float scale) {
  ShotsView& c = v.shots;
  c.scanned = true;
  c.now = v.clips.now;
  auto px = [&](int d) { return int(std::lround(float(d) * scale)); };
  for (size_t i = 0; i < v.clips.clips.size(); ++i) {
    const bool gif = i % 7 == 2;
    c.files.push_back({std::to_wstring(i), L"", gif ? L"javil-a.gif" : L"javil-a.png", gif ? 2'400'000u : 310'000u, v.clips.clips[i].written});
  }
  const auto of = [](int i, Size size) {
    auto e = std::make_shared<ClipPictures::Entry>();
    e->facts.w = 1280, e->facts.h = 720;
    e->picture = sample_scene(i, size);
    return e;
  };
  for (int i = 0; i < kGridCells; ++i) c.cell[size_t(i)] = of(i, {px(136), px(78)});
  auto bad = std::make_shared<ClipPictures::Entry>();
  bad->hr = E_FAIL;
  c.cell[10] = bad;
  c.cell[11] = nullptr;
  c.at.sel = 5;
  c.open = c.files[5];
  c.large = of(5, {px(740), px(416)});
}

}  // namespace javil::panel
