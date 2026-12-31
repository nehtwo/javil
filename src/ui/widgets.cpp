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

}  // namespace javil
