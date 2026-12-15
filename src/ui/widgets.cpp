#include "ui/widgets.h"

#include <cmath>

namespace javil {
namespace {

int S(int v, float scale) { return int(std::lround(double(v) * double(scale))); }

TextStyle style(float scale, bool bold, TextStyle::Align a = TextStyle::Left) {
  return TextStyle{14.0f * scale, bold, a};
}

// One line of text vertically centred in r.
void text_centered(Gfx& g, std::wstring_view s, RectI r, Rgb c, TextStyle st) {
  const Size m = g.measure(L"X", st);
  const int off = (r.h() - m.h) / 2;
  g.text(s, {r.l, r.t + (off > 0 ? off : 0), r.r, r.b}, c, st);
}

// Checkbox and radio rows: normal on base, inverted on hover/focus.
void paint_mark_row(Gfx& g, const Palette& pal, float scale, const Widget& w, std::wstring_view text) {
  const bool inv = w.inverted();
  if (inv) g.fill(w.rect, pal.highlight);
  const RectI r{w.rect.l + S(4, scale), w.rect.t, w.rect.r - S(4, scale), w.rect.b};
  text_centered(g, text, r, inv ? pal.base : pal.highlight, style(scale, false));
}

}  // namespace

void Widget::paint_focus(Gfx& g, const Palette& pal, float scale) const {
  const int gap = S(2, scale), w = S(2, scale), o = gap + w;
  g.frame({rect.l - o, rect.t - o, rect.r + o, rect.b + o}, pal.highlight, w);
}

void Button::paint(Gfx& g, const Palette& pal, float scale) {
  Rgb fill = pal.base, fg = pal.highlight;
  bool bold = false;
  if (primary) {
    fill = pal.dither;
    fg = pal.base;
    bold = true;
  }
  if (pressed) {
    fill = pal.dither;
    fg = pal.base;
  }
  if (inverted()) {
    fill = pal.highlight;
    fg = pal.base;
  }
  g.fill(rect, fill);
  text_centered(g, L"[ " + label + L" ]", rect, fg, style(scale, bold, TextStyle::Center));
  if (focus) paint_focus(g, pal, scale);
}

void Checkbox::paint(Gfx& g, const Palette& pal, float scale) {
  paint_mark_row(g, pal, scale, *this, (checked ? L"[x] " : L"[ ] ") + label);
  if (focus) paint_focus(g, pal, scale);
}

void Radio::paint(Gfx& g, const Palette& pal, float scale) {
  paint_mark_row(g, pal, scale, *this, (selected ? L"(*) " : L"( ) ") + label);
  if (focus) paint_focus(g, pal, scale);
}

bool animations_on() {
  BOOL on = TRUE;
  if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) on = TRUE;
  return on != FALSE;
}

HCURSOR load_pick_cursor(PickCursor c) {
  LPCWSTR id = IDC_CROSS;
  switch (c) {
    case PickCursor::Cross: break;
    case PickCursor::Move: id = IDC_SIZEALL; break;
    case PickCursor::SizeNWSE: id = IDC_SIZENWSE; break;
    case PickCursor::SizeNESW: id = IDC_SIZENESW; break;
    case PickCursor::SizeWE: id = IDC_SIZEWE; break;
    case PickCursor::SizeNS: id = IDC_SIZENS; break;
  }
  return LoadCursorW(nullptr, id);
}

bool KeyBox::caret_visible(uint64_t ms_since_listen) const {
  return caret_visible_at(ms_since_listen, animations_on());
}

void KeyBox::paint(Gfx& g, const Palette& pal, float scale) {
  const bool inv = inverted();
  const bool err = in_use && !inv && state.phase != KeyBoxState::Listening;
  const Rgb fg = inv || err ? pal.base : pal.highlight;
  g.fill(rect, inv ? pal.highlight : err ? pal.dither : pal.base);
  g.frame(rect, pal.highlight, S(2, scale));
  const RectI in{rect.l + S(8, scale), rect.t, rect.r - S(8, scale), rect.b};
  const TextStyle st = style(scale, false);
  if (state.phase == KeyBoxState::Listening) {
    const std::wstring s = L"PRESS KEYS";
    text_centered(g, s, in, fg, st);
    if (caret_visible(listen_ms)) {
      const Size m = g.measure(s, st);
      text_centered(g, L"_", {in.l + m.w, in.t, in.r, in.b}, fg, st);
    }
  } else {
    text_centered(g, hotkey_to_string(hotkey), in, fg, st);
  }
  if (!error.empty()) {
    const int top = rect.b + S(4, scale);
    g.text(error, {rect.l, top, rect.r, top + S(20, scale)}, pal.highlight, style(scale, true));
  }
  if (focus) paint_focus(g, pal, scale);
}

int Slider::value_at(int x, float scale) const {
  const int half = S(8, scale);
  return slider_value_from_x(x, rect.l + half, rect.r - half, min_value, max_value, step);
}

void Slider::paint(Gfx& g, const Palette& pal, float scale) {
  const bool inv = inverted();
  const Rgb fg = inv ? pal.base : pal.highlight;
  g.fill(rect, inv ? pal.highlight : pal.base);
  const int thumb = S(16, scale), track_h = S(12, scale);
  const int top = (rect.t + rect.b - track_h) / 2;
  g.frame({rect.l, top, rect.r, top + track_h}, fg, S(2, scale));
  const int span = std::max(max_value - min_value, 1);
  const int x = rect.l + int(std::lround(double(rect.w() - thumb) * double(value - min_value) / double(span)));
  const int ty = (rect.t + rect.b - thumb) / 2;
  g.fill({x, ty, x + thumb, ty + thumb}, fg);
  if (focus) paint_focus(g, pal, scale);
}

int ListPopup::row_height(float scale) const { return S(24, scale); }

int ListPopup::hit_test(int x, int y, float scale) const {
  const int bd = S(2, scale);
  if (!contains(x, y) || y < rect.t + bd) return -1;
  const int i = top + (y - rect.t - bd) / row_height(scale);
  return i < int(rows.size()) ? i : -1;
}

void ListPopup::paint(Gfx& g, const Palette& pal, float scale) {
  const int bd = S(2, scale), rh = row_height(scale);
  g.fill(rect, pal.base);
  g.frame(rect, pal.highlight, bd);
  const int inv = list_inverted_row(selected, hover_row);
  const int n = int(rows.size()) + (note.empty() ? 0 : 1);
  for (int i = top; i < n; ++i) {
    const int k = i - top;
    const RectI row{rect.l + bd, rect.t + bd + k * rh, rect.r - bd, rect.t + bd + (k + 1) * rh};
    if (row.b > rect.b - bd) break;
    const RectI text_r{row.l + S(8, scale), row.t, row.r - S(8, scale), row.b};
    if (i == int(rows.size())) {
      text_centered(g, note, text_r, pal.dither, style(scale, false));
      break;
    }
    const bool sel = i == inv;
    if (sel) g.fill(row, pal.highlight);
    text_centered(g, rows[size_t(i)], text_r, sel ? pal.base : pal.highlight, style(scale, false));
  }
}

}  // namespace javil
