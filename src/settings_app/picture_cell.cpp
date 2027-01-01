#include "settings_app/picture_cell.h"

#include <algorithm>

namespace javil::panel {

constexpr int kPlayingSlot = 41;

std::wstring when_of(const ClipFile& c, const SYSTEMTIME& now) {
  const FILETIME f{DWORD(c.written), DWORD(c.written >> 32)};
  SYSTEMTIME utc{}, local{};
  FileTimeToSystemTime(&f, &utc);
  SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
  return clip_when(local, now);
}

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

void picture(const PaintKit& k, int slot, RectI d, const ClipFrame& f, bool enlarge) {
  const RectI p = k.m.at(d);
  RectI to = fitted(p, f.w, f.h);
  if (!enlarge && f.w <= p.w() && f.h <= p.h()) {
    to.l = p.l + (p.w() - f.w) / 2, to.t = p.t + (p.h() - f.h) / 2;
    to.r = to.l + f.w, to.b = to.t + f.h;
  }
  k.g.fill(p, k.pc.screen);
  k.g.video_frame(slot, f.w, f.h, f.px, {0, 0, f.w, f.h}, to, f.id);
}

void centred(const PaintKit& k, std::wstring_view s, RectI d) {
  const int w = text_w(s.size()), x = (d.l + d.r - w) / 2, y = (d.t + d.b) / 2 - kLine / 2;
  const RectI r{x, y, x + w, y + kLine};
  plate(k.g, k.m.at(r), k.scr, k.sc);
  label(k.g, s, k.m.at(r), k.scr, k.sc);
}

void pair_line(const PaintKit& k, const std::wstring& left, const std::wstring& right, RectI d, Ink c) {
  const int room = d.w() / text_w(1) - (right.empty() ? 0 : int(right.size()) + 1);
  label(k.g, device_label(left, size_t(std::max(room, 0))), k.m.at(d), c, k.sc);
  label(k.g, right, k.m.at(d), c, k.sc, TextStyle::Right);
}

void group_row(const PaintKit& k, RectI d, const std::wstring& name, int count, bool chosen, bool hover, bool focus) {
  if (chosen) k.g.fill(k.m.at(d), k.pc.screen_ink);
  else if (hover) k.g.frame(k.m.at(d), k.pc.screen_ink, design_px(1, k.sc));
  const int mid = (d.t + d.b - kLine) / 2;
  pair_line(k, name, std::to_wstring(count), {d.l + 4, mid, d.r - 4, mid + kLine}, chosen ? Ink{k.pc.screen_ink, k.pc.screen} : k.scr);
  if (chosen && focus) focus_outline(k.g, k.m.at(d), k.scr, k.sc);
}

void paint_cell(const PaintKit& k, const ClipRects& r, int slot, const PictureCell& c) {
  const int u = design_px(1, k.sc);
  const RectI d = r.picture, p = k.m.at(d);
  const ClipFrame* still = c.entry && c.entry->picture.w ? &c.entry->picture : nullptr;
  if (c.playing) {
    picture(k, kPlayingSlot, d, *c.playing, c.enlarge);
  } else if (still) {
    picture(k, slot, d, *still, c.enlarge);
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
  pair_line(k, c.top_left, c.top_right, r.line1, ink);
  if (r.line2.w() > 0) {
    if (c.sure) label(k.g, L"SURE?", k.m.at(r.line2), ink, k.sc);
    else pair_line(k, c.left, c.right, r.line2, ink);
  }
  if (c.focus) focus_outline(k.g, k.m.at(r.all), k.scr, k.sc);
}

}  // namespace javil::panel
