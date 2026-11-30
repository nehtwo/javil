#include "ui/render_test.h"

#include <windows.h>

#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <string>

#include "core/dither.h"
#include "ui/gfx.h"
#include "ui/widgets.h"

namespace javil {
namespace {

const wchar_t* arg_value(int argc, wchar_t** argv, const wchar_t* name) {
  for (int i = 1; i + 1 < argc; ++i)
    if (std::wcscmp(argv[i], name) == 0) return argv[i + 1];
  return nullptr;
}

}  // namespace

int run_render_test(int argc, wchar_t** argv) {
  const wchar_t* png = arg_value(argc, argv, L"--render-test");
  const wchar_t* theme_arg = arg_value(argc, argv, L"--theme");
  const wchar_t* scale_arg = arg_value(argc, argv, L"--scale");
  if (!png || !theme_arg || !scale_arg) return 2;
  auto theme = theme_from_key(theme_arg);
  if (!theme) return 2;
  const float scale = std::wcstof(scale_arg, nullptr);
  if (!(scale >= 0.5f && scale <= 8.0f)) return 2;
  const Palette pal = palette_for(*theme);

  auto S = [&](int v) { return int(std::lround(double(v) * double(scale))); };
  const int W = S(480), H = S(330) + 140 + S(400);

  Gfx g;
  if (!g.init_wic(UINT(W), UINT(H))) return 3;
  g.set_scale(scale);
  g.set_aliased_text(true);

  const TextStyle reg14{14.0f * scale, false, TextStyle::Left};
  const TextStyle bold14{14.0f * scale, true, TextStyle::Left};
  const TextStyle reg12{12.0f * scale, false, TextStyle::Left};
  const TextStyle bold12{12.0f * scale, true, TextStyle::Left};
  auto aligned = [](TextStyle s, TextStyle::Align a) {
    s.align = a;
    return s;
  };

  g.begin();
  g.fill({0, 0, W, H}, pal.base);
  const int gut = S(12);

  // Header: pixel text at scale 3 on the left, the 32-art logo at scale 4 on the right, a 2px border between.
  g.pixel_text("javil", gut, gut, 3, pal.highlight);
  g.pixel_art(kLogo32, 32, W - gut - 32 * 4, gut, 4, pal);
  int y = gut + 7 * 3 + gut;
  g.frame({gut, y, W - 2 * gut - 32 * 4, y + S(24)}, pal.highlight, S(2));

  // Fonts: both weights at 14 and 12.
  y = gut + 128 + gut;
  const int lh = S(20);
  auto line = [&](const wchar_t* s, TextStyle st, Rgb c) {
    g.text(s, {gut, y, W - gut, y + lh}, c, st);
    y += lh;
  };
  line(L"IBM PLEX MONO 400 14 JAVIL 0123", reg14, pal.highlight);
  line(L"IBM PLEX MONO 700 14 JAVIL 0123", bold14, pal.highlight);
  line(L"IBM PLEX MONO 400 12 JAVIL 0123", reg12, pal.highlight);
  line(L"IBM PLEX MONO 700 12 JAVIL 0123", bold12, pal.highlight);
  line(L"DITHER COLOUR TEXT", reg14, pal.dither);

  // Alignment inside a framed box; measure() drives the width of the underline.
  const RectI box{gut, y + S(4), W - gut, y + S(4) + 3 * lh + S(8)};
  g.frame(box, pal.dither, S(2));
  const RectI in{box.l + S(8), box.t + S(4), box.r - S(8), box.b - S(4)};
  g.text(L"LEFT", {in.l, in.t, in.r, in.t + lh}, pal.highlight, aligned(reg14, TextStyle::Left));
  g.text(L"CENTER", {in.l, in.t + lh, in.r, in.t + 2 * lh}, pal.highlight, aligned(reg14, TextStyle::Center));
  g.text(L"RIGHT", {in.l, in.t + 2 * lh, in.r, in.t + 3 * lh}, pal.highlight, aligned(bold14, TextStyle::Right));
  const Size m = g.measure(L"LEFT", reg14);
  if (m.w <= 0 || m.h <= 0) return 4;
  g.fill({in.l, in.t + lh - S(2), in.l + m.w, in.t + lh}, pal.dither);
  y = box.b + S(8);

  // Widgets: normal, hover, focus and checked/selected states.
  const int rowh = S(24), step = S(36), cw = S(100), cg = S(16);
  y += S(4);  // room for the focus outline
  auto cell = [&](int i, int row) { return RectI{gut + S(4) + i * (cw + cg), y + row * step, gut + S(4) + i * (cw + cg) + cw, y + row * step + rowh}; };

  Button b0, b1, b2, b3, b4;
  b0.label = L"RECORD";
  b1.label = L"HOVER";  b1.hover = true;
  b2.label = L"FOCUS";  b2.focus = true;
  b3.label = L"PRIMARY"; b3.primary = true;
  b4.label = L"PRIMARY"; b4.primary = true; b4.hover = true;
  Button* btns[5] = {&b0, &b1, &b2, &b3, &b4};
  for (int i = 0; i < 4; ++i) { btns[i]->rect = cell(i, 0); btns[i]->paint(g, pal, scale); }
  b4.rect = cell(0, 1);
  b4.paint(g, pal, scale);
  Button pr;
  pr.label = L"PRESSED"; pr.pressed = true; pr.rect = cell(1, 1);
  pr.paint(g, pal, scale);

  Checkbox c0, c1, c2, c3;
  c0.label = L"OFF";
  c1.label = L"ON";  c1.checked = true;
  c2.label = L"HOVER"; c2.checked = true; c2.hover = true;
  c3.label = L"FOCUS"; c3.focus = true;
  Checkbox* cbs[4] = {&c0, &c1, &c2, &c3};
  for (int i = 0; i < 4; ++i) { cbs[i]->rect = cell(i, 2); cbs[i]->paint(g, pal, scale); }

  Radio r0, r1, r2, r3;
  r0.label = L"OFF";
  r1.label = L"ON";  r1.selected = true;
  r2.label = L"HOVER"; r2.hover = true;
  r3.label = L"FOCUS"; r3.selected = true; r3.focus = true;
  Radio* rbs[4] = {&r0, &r1, &r2, &r3};
  for (int i = 0; i < 4; ++i) { rbs[i]->rect = cell(i, 3); rbs[i]->paint(g, pal, scale); }

  KeyBox k0, k1, k2;
  k0.hotkey = {MOD_ALT | MOD_SHIFT, 'R'};
  k1.state.phase = KeyBoxState::Listening; k1.focus = true; k1.listen_ms = 0;
  k2.hotkey = {MOD_ALT | MOD_SHIFT, 'D'}; k2.hover = true;
  k2.error = L"IN USE BY STOP";
  KeyBox* kbs[3] = {&k0, &k1, &k2};
  const int kw = (W - 2 * gut - 2 * cg - S(8)) / 3;
  for (int i = 0; i < 3; ++i) {
    kbs[i]->rect = {gut + S(4) + i * (kw + cg), y + 4 * step, gut + S(4) + i * (kw + cg) + kw, y + 4 * step + rowh};
    kbs[i]->paint(g, pal, scale);
  }

  Slider s0, s1, s2;
  s0.value = 0;
  s1.value = 60; s1.hover = true;
  s2.value = 100; s2.focus = true;
  Slider* sls[3] = {&s0, &s1, &s2};
  for (int i = 0; i < 3; ++i) {
    sls[i]->rect = {gut + S(4) + i * (kw + cg), y + 5 * step + S(20), gut + S(4) + i * (kw + cg) + kw, y + 5 * step + S(20) + rowh};
    sls[i]->paint(g, pal, scale);
  }

  ListPopup lp;
  lp.rows = {L"ORIGINAL", L"1080P", L"720P"};
  lp.selected = 1;
  lp.rect = {gut + S(4), y + 6 * step + S(20), gut + S(4) + S(160), y + 6 * step + S(20) + 3 * S(24) + S(4)};
  lp.paint(g, pal, scale);
  y = lp.rect.b + gut;

  // Dither strips: five brightnesses with base/dither, then dither/highlight.
  const int dot = dot_size_px(scale);
  const float levels[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
  const int sw = (W - 2 * gut - 4 * S(8)) / 5, sh = S(28);
  for (int i = 0; i < 5; ++i) {
    const int x = gut + i * (sw + S(8));
    g.dither_fill({x, y, x + sw, y + sh}, pal.base, pal.dither, levels[i], dot);
    g.dither_fill({x, y + sh + S(8), x + sw, y + 2 * sh + S(8)}, pal.dither, pal.highlight, levels[i], dot);
  }
  y += 2 * sh + S(8) + gut;
  g.fill({gut, y, W - gut, y + S(4)}, pal.dither);
  if (y + S(4) + gut > H) {
    g.end();
    return 5;  // layout overflowed the canvas
  }

  if (FAILED(g.end())) return 6;
  return g.save_png(png) ? 0 : 7;
}

}  // namespace javil
