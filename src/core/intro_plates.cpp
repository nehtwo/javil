#include "core/intro_plates.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "core/dither.h"
#include "core/gabriel.h"
#include "core/pixel_font.h"
#include "core/symbols.h"
#include "core/wordmark.h"

namespace javil {
namespace {

// The layouts are drawn up at this size and scaled to the window.
constexpr float kTallW = 640, kTallH = 905, kWideW = 1040, kWideH = 680;
constexpr float kPi = 3.14159265f;

float share(double t, double from, double over) { return float(std::clamp((t - from) / over, 0.0, 1.0)); }
float unit1(float v) { return std::clamp(v, 0.0f, 1.0f); }

// A fixed scatter of values 0..1.
float scatter(int i) {
  uint32_t h = uint32_t(i) * 2654435761u;
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  return float(h & 0xFFFFFF) / float(0x1000000);
}

constexpr auto kAll = [](int, int) { return true; };

}  // namespace

bool plate_is_wide(IntroScene s) { return s == IntroScene::Altarpiece || s == IntroScene::Spoken; }

int plate_cell(int window_w, IntroScene s) {
  return std::max(1, int(std::lround(float(window_w) / (plate_is_wide(s) ? 1235.0f : 760.0f))));
}

Size plate_window_size(Size work, IntroScene s) {
  const bool wide = plate_is_wide(s);
  const double aw = wide ? kWideW : kArtW, ah = wide ? kWideH : kArtH;
  double h = (wide ? 0.74 : 0.88) * work.h, w = h * aw / ah;
  const double most = (wide ? 0.80 : 0.92) * work.w;
  if (w > most) {
    w = most;
    h = w * ah / aw;
  }
  const int c = plate_cell(int(w), s);
  return {std::max(c, int(w) / c * c), std::max(c, int(h) / c * c)};
}

IntroPlate::IntroPlate(IntroScene scene, int cols, int rows, const ToneMap* art)
    : scene_(scene), w_(std::max(cols, 1)), h_(std::max(rows, 1)) {
  const bool wide = plate_is_wide(scene);
  unit_ = std::min(float(w_) / (wide ? kWideW : kTallW), float(h_) / (wide ? kWideH : kTallH));
  px_.resize(size_t(w_) * size_t(h_));
  if (art && art->w == kArtW && art->h == kArtH) {
    map_.resize(size_t(kArtW) * size_t(kArtH));
    for (int y = 0; y < kArtH; ++y)
      for (int x = 0; x < kArtW; ++x) map_[size_t(y * kArtW + x)] = float(art->tone(x, y)) / 15.0f;
  }
  if (scene == IntroScene::Altarpiece) make_doors();
}

void IntroPlate::move(const ArtMotion& a) {
  if (map_.empty()) return;
  constexpr RectI b = ArtMotion::kBox;
  for (int y = b.t; y < b.b; ++y)
    for (int x = b.l; x < b.r; ++x) map_[size_t(y * kArtW + x)] = a.tone(x, y);
  ++moved_;
}

int IntroPlate::r(float design) const { return int(std::lround(design * unit_)); }

void IntroPlate::set(int x, int y, bool ink) {
  if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
  if (a_ < 1 && a_ <= bayer_threshold(x, y)) return;
  px_[size_t(y) * size_t(w_) + size_t(x)] = ink;
}

void IntroPlate::rect(int x, int y, int w, int h, bool ink) {
  const int l = std::max(x, 0), t = std::max(y, 0), rr = std::min(x + w, w_), b = std::min(y + h, h_);
  if (l >= rr) return;
  for (int j = t; j < b; ++j) {
    uint8_t* row = &px_[size_t(j) * size_t(w_)];
    if (a_ >= 1) {
      std::fill(row + l, row + rr, uint8_t(ink));
      continue;
    }
    for (int k = 0; k < 4; ++k)
      if (a_ > bayer_threshold(l + k, j))
        for (int i = l + k; i < rr; i += 4) row[i] = ink;
  }
}

void IntroPlate::frame(int x, int y, int w, int h, bool ink, int n) {
  rect(x, y, w, n, ink);
  rect(x, y + h - n, w, n, ink);
  rect(x, y, n, h, ink);
  rect(x + w - n, y, n, h, ink);
}

// The rule with small squares in its corners that the Settings window's picture has.
void IntroPlate::trim(int x, int y, int w, int h, bool ink) {
  rect(x, y, w, h, !ink);
  for (int in : {0, 3, 5}) frame(x + in, y + in, w - 2 * in, h - 2 * in, ink);
  for (const auto& [cx, cy] : {std::pair{x, y}, {x + w - 9, y}, {x, y + h - 9}, {x + w - 9, y + h - 9}}) {
    rect(cx, cy, 9, 9, !ink);
    frame(cx, cy, 9, 9, ink);
    rect(cx + 3, cy + 3, 3, 3, ink);
  }
}

void IntroPlate::edge(bool ink) {
  frame(0, 0, w_, h_, ink, 2);
  frame(4, 4, w_ - 8, h_ - 8, ink);
}

// Reads the picture for the cells [l, rr) x [t, b) of a piece, a blended map row at a time.
void IntroPlate::fill_tones(Piece& p, int l, int t, int rr, int b) const {
  if (l >= rr || t >= b) return;
  // A cell of more than a map pixel takes the middle of four, or thin lines would come and go.
  const float q = p.step > 0.8f ? p.step * 0.27f : 0.0f;
  struct Spot {
    int i;
    float f, on;
  };
  const auto spot = [](float v, int most) {
    const int i = int(std::floor(v));
    return i < 0 || i >= most - 1 ? Spot{0, 0, 0} : Spot{i, v - float(i), 1};
  };
  std::vector<Spot> left(size_t(rr - l)), right(size_t(rr - l));
  for (int x = l; x < rr; ++x) {
    const float mx = p.sx + float(x) * p.step;
    left[size_t(x - l)] = spot(mx - q, kArtW);
    right[size_t(x - l)] = spot(mx + q, kArtW);
  }
  std::vector<float> row(size_t(kArtW) + 1), line(size_t(rr - l));
  const int c0 = std::clamp(int(std::floor(p.sx + float(l) * p.step - q)) - 1, 0, kArtW),
            c1 = std::clamp(int(std::ceil(p.sx + float(rr) * p.step + q)) + 2, 0, kArtW);
  for (int y = t; y < b; ++y) {
    const float my = p.sy + float(y) * p.step;
    const Spot up = spot(my - q, kArtH), low = spot(my + q, kArtH);
    const float *u0 = &map_[size_t(up.i * kArtW)], *u1 = u0 + kArtW, *l0 = &map_[size_t(low.i * kArtW)], *l1 = l0 + kArtW;
    const float ua = (1 - up.f) * up.on / 2, ub = up.f * up.on / 2, la = (1 - low.f) * low.on / 2, lb = low.f * low.on / 2;
    for (int i = c0; i < c1; ++i) row[size_t(i)] = u0[i] * ua + u1[i] * ub + l0[i] * la + l1[i] * lb;
    for (int i = 0; i < rr - l; ++i) {
      const Spot &m = left[size_t(i)], &n = right[size_t(i)];
      const float one = (row[size_t(m.i)] * (1 - m.f) + row[size_t(m.i) + 1] * m.f) * m.on;
      const float two = (row[size_t(n.i)] * (1 - n.f) + row[size_t(n.i) + 1] * n.f) * n.on;
      line[size_t(i)] = (one + two) / 2;
    }
    const size_t at = size_t(y) * size_t(p.w) + size_t(l);
    if (p.lit) {
      for (int i = 0; i < rr - l; ++i) p.bright[at + size_t(i)] = 1 - unit1((line[size_t(i)] - 0.28f) / 0.44f);
      continue;
    }
    float over[4];  // ink where the tone is more than this
    for (int i = 0; i < 4; ++i) over[i] = 0.28f + 0.44f * bayer_threshold(p.x + l + i, p.y + y);
    uint8_t* out = &p.ink[at];
    for (int i = 0; i < rr - l; ++i) out[i] = line[size_t(i)] > over[i & 3];
  }
}

const IntroPlate::Piece& IntroPlate::piece(int slot, float sx, float sy, float step, int x, int y, int w, int h, bool lit) {
  Piece& p = pieces_[size_t(slot)];
  if (p.sx != sx || p.sy != sy || p.step != step || p.x != x || p.y != y || p.w != w || p.h != h) {
    p.sx = sx, p.sy = sy, p.step = step, p.x = x, p.y = y, p.w = w, p.h = h, p.lit = lit;
    const size_t n = size_t(w) * size_t(h);
    lit ? p.bright.resize(n) : p.ink.resize(n);
    fill_tones(p, 0, 0, w, h);
  } else if (p.moved != moved_) {  // only the part that moves is read again
    constexpr RectI b = ArtMotion::kBox;
    const auto cell = [&](int v, float o, int most, int more) { return std::clamp(int((float(v) - o) / step) + more, 0, most); };
    fill_tones(p, cell(b.l, sx, w, -2), cell(b.t, sy, h, -2), cell(b.r, sx, w, 3), cell(b.b, sy, h, 3));
  }
  p.moved = moved_;
  return p;
}

template <class Shown>
void IntroPlate::art(int slot, float sx, float sy, float step, int x, int y, int w, int h, Shown shown) {
  if (map_.empty() || w <= 0 || h <= 0) return;
  const Piece& p = piece(slot, sx, sy, step, x, y, w, h, false);
  const int i0 = std::max(0, -x), i1 = std::min(w, w_ - x);
  for (int j = std::max(0, -y); j < std::min(h, h_ - y); ++j) {
    const uint8_t* from = &p.ink[size_t(j) * size_t(w)];
    if (a_ < 1) {
      for (int i = i0; i < i1; ++i)
        if (shown(x + i, y + j)) set(x + i, y + j, from[i]);
      continue;
    }
    uint8_t* to = &px_[size_t(y + j) * size_t(w_)] + x;
    for (int i = i0; i < i1; ++i)
      if (shown(x + i, y + j)) to[i] = from[i];
  }
}

void IntroPlate::art(int slot, float sx, float sy, float step, int x, int y, int w, int h) {
  art(slot, sx, sy, step, x, y, w, h, kAll);
}

// Font columns [from, to) of a word, with a margin of the other colour round them.
void IntroPlate::word(const PixelWord& bits, int x, int y, int k, bool ink, int halo, int from, int to) {
  to = std::min(to, bits.width());
  for (int pass = halo > 0 ? 0 : 1; pass < 2; ++pass)
    for (int j = 0; j < bits.rows; ++j)
      for (int i = from; i < to; ++i) {
        if (!bits.at(i, j)) continue;
        const int g = pass ? 0 : halo;
        rect(x + (i - from) * k - g, y + j * k - g, k + 2 * g, k + 2 * g, pass ? ink : !ink);
      }
}

void IntroPlate::name(int x, int y, int k, bool ink, int halo, int from, int to) {
  const PixelWord& n = javil_wordmark();
  to = std::min(to, n.width());
  if (to <= from) return;
  name_.push_back({x, y, k, from, to});
  name_ink_ = ink;
  word(n, x, y, k, ink, halo, from, to);
}

void IntroPlate::symbol(int s, int x, int y, int k, bool ink) {
  for (int j = 0; j < kSymbol; ++j)
    for (int i = 0; i < kSymbol; ++i)
      if (symbol_at(s, i, j)) rect(x + i * k, y + j * k, k, k, ink);
}

void IntroPlate::small_symbol(int s, int x, int y, bool ink) {
  for (int j = 0; j < kSymbolSmall; ++j)
    for (int i = 0; i < kSymbolSmall; ++i)
      if (symbol_small_at(s, i, j)) set(x + i, y + j, ink);
}

void IntroPlate::letter(wchar_t c, int x, int y, int k, bool ink) {
  for (int j = 0; j < kPixelFontH; ++j)
    for (int i = 0; i < kPixelFontW; ++i)
      if (pixel_font_at(c, i, j)) rect(x + i * k, y + j * k, k, k, ink);
}

void IntroPlate::line(std::wstring_view s, int x, int y, int k, bool ink) {
  for (wchar_t c : s) {
    letter(c, x, y, k, ink);
    x += kPixelFontW * k;
  }
}

template <class F>
void IntroPlate::fade(double t, double from, double over, F f) {
  const float was = a_;
  a_ = was * ease_out(share(t, from, over));
  if (a_ > 0) f();
  a_ = was;
}

// New words dither in over the old ones' place.
float IntroPlate::words_in(const PlateView& v) const {
  return ease_out(float(std::clamp(v.quote_s * 1000 / kIntroQuoteFadeMs, 0.0, 1.0)));
}

namespace {
const GabrielQuote& quote_of(const PlateView& v) {
  const auto all = gabriel_quotes();
  return all[size_t(std::clamp(v.quote, 0, int(all.size()) - 1))];
}
}  // namespace

RectI IntroPlate::say(const PlateView& v, RectI box, int most, bool ink, Align al, Stand st, bool with_ref, int letters) {
  const GabrielQuote& q = quote_of(v);
  const FittedText f = fit_text(q.text, box.w(), box.h(), most, with_ref);
  const int top = st == Stand::Top ? box.t : st == Stand::Low ? box.b - f.h : box.t + (box.h() - f.h) / 2;
  words_ = box;
  const float was = a_;
  a_ *= words_in(v);
  int y = top;
  const int mid = (box.l + box.r) / 2;
  for (const std::wstring& l : f.lines) {
    const std::wstring_view now = std::wstring_view(l).substr(0, size_t(std::max(letters, 0)));
    line(now, al == Align::Left ? box.l : mid - int(l.size()) * kPixelFontW * f.unit / 2, y, f.unit, ink);
    letters -= int(l.size());
    y += f.line_h;
  }
  if (with_ref)
    line(q.ref, al == Align::Left ? box.l : mid - int(q.ref.size()) * kPixelFontW * f.ref_unit / 2, y, f.ref_unit, ink);
  a_ = was;
  return {box.l, top, box.r, top + f.h};
}

// Centred on cx, from y down, all in design pixels.
void IntroPlate::onward(const PlateView& v, float cx, float y, float w, float h, bool ink) {
  const int bw = r(w), bh = r(h), x = r(cx) - bw / 2, t = r(y);
  button_ = {x, t, x + bw, t + bh};
  trim(x, t, bw, bh, ink);
  const bool on = v.pointed;
  if (on) rect(x + 8, t + 8, bw - 16, bh - 16, ink);
  const PixelWord& o = onward_word();
  const int k = std::max(1, std::min((bh - 24) / o.rows, (bw - 24) / o.width()));
  word(o, x + (bw - o.width() * k) / 2, t + (bh - o.rows * k) / 2, k, on ? !ink : ink);
}

// Rays open in the arch, round the name.
void IntroPlate::draw_arch(const PlateView& v) {
  art(0, 0, 0, float(kArtW) / float(w_), 0, 0, w_, h_);
  const float cx = u(321.8f), cy = u(323.9f), rx = u(263), ry = u(220.6f);
  if (rays_.empty())
    for (int y = int(cy - ry); y < int(cy); ++y)
      for (int x = int(cx - rx); x < int(cx + rx) + 1; ++x) {
        const float dx = (float(x) - cx) / rx, dy = (float(y) - cy) / ry, d = std::hypot(dx, dy);
        if (d >= 1 || x < 0 || x >= w_ || y < 0) continue;
        const float turn = std::atan2(cy - float(y), float(x) - cx) / kPi * 36;
        rays_.push_back({y * w_ + x, d, std::abs(turn - std::floor(turn) - 0.5f) * 2});
      }
  const float open = ease_in_out(share(v.s, 0.1, 2.2));
  for (const Ray& q : rays_)
    if (q.reach < open || q.reach > 0.975f) px_[size_t(q.at)] = q.reach > 0.975f || (q.reach > 0.5f && q.edge < q.reach - 0.5f);

  const PixelWord& name = javil_wordmark();
  const int k = std::max(1, int(u(4))), ny = r(122), halo = std::max(3, r(5));
  fade(v.s, 0.9, 0.9, [&] { this->name(int(cx) - name.width() * k / 2, ny, k, true, halo); });
  fade(v.s, 1.7, 0.6, [&] {
    const int t = ny + name.rows * k + r(8), b = int(cy) - r(5), half = r(222);
    const FittedText f = fit_text(quote_of(v).text, 2 * half, b - t, std::max(1, int(std::lround(u(2)))), true);
    rect(int(cx) - f.w / 2 - r(10), t + (b - t - f.h) / 2 - 2, f.w + 2 * r(10), f.h + 2, false);
    say(v, {int(cx) - half, t, int(cx) + half, b}, f.unit, true, Align::Centre, Stand::Middle, true);
  });
  fade(v.s, 2.5, 0.5, [&] { onward(v, 320, 828, 250, 58); });
  edge();
}

// A roller inks the picture on, then the name is stamped.
void IntroPlate::draw_press(const PlateView& v) {
  const int t = r(252), h = r(428), l = r(40), w = w_ - 2 * l;
  const float p = ease_in_out(share(v.s, 0.15, 2));
  const int roll = t - r(20) + int(p * float(h + r(40))), wet = r(10);
  art(0, 90, 648, 708.0f / float(w), l, t, w, h,
      [&](int x, int y) { return y < roll - wet || (y < roll + wet && scatter(x * 7919 + y) < 0.5f); });
  frame(l - 4, t - 4, w + 8, h + 8, true);
  frame(l - 7, t - 7, w + 14, h + 14, true);
  if (p > 0 && p < 1) {
    const int thick = r(13), out = r(14);
    rect(out, roll - thick, w_ - 2 * out, 2 * thick, true);
    for (int y = 2 - thick; y < thick - 2; ++y)
      for (int x = out + 2; x < w_ - out - 2; ++x)
        if (0.5f + 0.5f * std::cos(float(y) / float(thick) * 1.7f + 0.6f) > 1.1f * bayer_threshold(x, y + 64)) set(x, roll + y, false);
    rect(out - r(8), roll - r(4), r(8), r(8), true);
    rect(w_ - out, roll - r(4), r(8), r(8), true);
  }
  if (const float s = share(v.s, 2.1, 0.16); s > 0) {
    const PixelWord& name = javil_wordmark();
    const int k = std::max(1, int(u(6.05f))) + (s < 1 ? 1 : 0);
    const int shake = s >= 1 && v.s < 2.4 ? int(std::lround(3 * std::sin(v.s * 90) * (1 - share(v.s, 2.26, 0.14)))) : 0;
    this->name(w_ / 2 - name.width() * k / 2 + shake, (t - r(7) - name.rows * k) / 2 + r(3) + shake, k, true);
  }
  fade(v.s, 2.5, 0.5, [&] {
    say(v, {l, r(698), w_ - l, r(817)}, std::max(1, int(u(2.05f))), true, Align::Left, Stand::Top, true);
    onward(v, 498, 818, 204, 56);
  });
  edge();
}

// Dark, until the dove lights the room; the pointer carries a light of its own.
void IntroPlate::draw_light(const PlateView& v) {
  std::fill(px_.begin(), px_.end(), uint8_t(1));
  const float lit = ease_in_out(share(v.s, 0.3, 2.4));
  const float reach = u(30 + lit * 330 + 6 * float(std::sin(v.s * 3))), cx = u(432.8f), cy = u(526.9f), own = u(120);
  const RectI box{r(40), r(706), w_ - r(40), r(826)};
  const int most = std::max(1, int(u(2.05f)));
  const float words_t = float(box.b - fit_text(quote_of(v).text, box.w(), box.h(), most, true).h), soft = u(70);
  const float mine = v.light * share(v.s, 2.4, 0.5);
  if (bare_ >= 0) std::fill(px_.begin(), px_.end(), uint8_t(bare_));
  else glow_.assign(v.out_s >= 0 ? px_.size() : 0, 0.0f);
  if (!map_.empty() && bare_ < 0) {
    const Piece& p = piece(0, 0, 0, float(kArtW) / float(w_), 0, 0, w_, h_, true);
    if (from_dove_.empty())
      for (int y = 0; y < h_; ++y)
        for (int x = 0; x < w_; ++x) from_dove_.push_back(1.15f * std::hypot(float(x) - cx, (float(y) - cy) * 0.95f));
    std::vector<float> light(static_cast<size_t>(w_));
    for (int y = 0; y < h_; ++y) {
      const float all = unit1(lit * 3) * unit1((words_t - float(y)) / soft);
      if (all <= 0) continue;
      const size_t row = size_t(y) * size_t(w_);
      const float *far_off = &from_dove_[row], *bright = &p.bright[row];
      const float near_in = 1 / reach;
      for (int x = 0; x < w_; ++x) light[size_t(x)] = std::min(1.25f - far_off[x] * near_in, 1.0f);
      const float ey = float(y) - v.light_y;
      if (mine > 0 && std::abs(ey) < own) {
        const int most_x = std::min(w_, int(v.light_x + own) + 1);
        for (int x = std::max(0, int(v.light_x - own)); x < most_x; ++x) {
          const float ex = float(x) - v.light_x;
          light[size_t(x)] = std::max(light[size_t(x)], mine * unit1(1.2f - std::sqrt(ex * ex + ey * ey) / own * 1.2f));
        }
      }
      float less[4];  // ink where less light than this comes back from the paper
      for (int i = 0; i < 4; ++i) less[i] = (1 - bayer_threshold(i, y)) / all;
      uint8_t* out = &px_[row];
      for (int x = 0; x < w_; ++x) out[x] = light[size_t(x)] * bright[x] < less[x & 3];
      if (v.out_s >= 0)
        for (int x = 0; x < w_; ++x) glow_[row + size_t(x)] = std::max(light[size_t(x)], 0.0f) * bright[x] * all;
    }
  }
  const PixelWord& name = javil_wordmark();
  const int k = std::max(1, int(u(6.05f)));
  fade(v.s, 1.6, 0.9, [&] { this->name(w_ / 2 - name.width() * k / 2, r(60), k, false, std::max(3, r(6))); });
  fade(v.s, 2.2, 0.6, [&] { say(v, box, most, false, Align::Centre, Stand::Low, true); });
  fade(v.s, 2.5, 0.5, [&] { onward(v, 320, 834, 250, 54, false); });
  frame(4, 4, w_ - 8, h_ - 8, false);
}

// The closed doors, light on dark: two leaves of eight sunk panels, every cross in one of its own.
void IntroPlate::make_doors() {
  std::fill(px_.begin(), px_.end(), uint8_t(1));
  const int leaf = w_ / 2, rim = r(16), gap = r(14);
  int next = 0;
  for (int side = 0; side < 2; ++side) {
    const int x0 = side ? w_ - leaf : 0;
    frame(x0 + rim / 2, rim / 2, leaf - rim, h_ - rim, false, 2);
    const int pw = (leaf - 2 * rim - 3 * gap) / 2, ph = (h_ - 2 * rim - 5 * gap) / 4;
    for (int row = 0; row < 4; ++row)
      for (int col = 0; col < 2; ++col) {
        while (next == 3 || next == 4) ++next;  // Alpha and Omega are letters
        const int x = x0 + rim + gap + col * (pw + gap), y = rim + gap + row * (ph + gap), deep = r(13);
        frame(x, y, pw, ph, false, 2);
        // The slopes down to the panel: light falls on the lower and the right one.
        for (int d = 2; d < deep; ++d)
          for (int i = d; i < pw - d; ++i) {
            if (((i + d) & 3) == 0) set(x + i, y + d, false);
            if (((i + d) & 1) == 0) set(x + i, y + ph - 1 - d, false);
          }
        for (int d = 2; d < deep; ++d)
          for (int j = d; j < ph - d; ++j) {
            if (((j + d) & 3) == 0) set(x + d, y + j, false);
            if (((j + d) & 1) == 0) set(x + pw - 1 - d, y + j, false);
          }
        frame(x + deep, y + deep, pw - 2 * deep, ph - 2 * deep, false);
        const int k = std::max(1, (ph - 2 * deep - r(10)) / kSymbol);
        symbol(next++ % kSymbolCount, x + (pw - kSymbol * k) / 2, y + (ph - kSymbol * k) / 2, k, false);
      }
    // A ring to pull it by.
    const float hx = float(side ? x0 + rim : x0 + leaf - rim) + (side ? u(6) : -u(6)), hy = float(h_) / 2, ring = u(17);
    for (int y = int(hy - ring) - 3; y < int(hy + ring) + 4; ++y)
      for (int x = int(hx - ring) - 3; x < int(hx + ring) + 4; ++x) {
        const float d = std::hypot(float(x) - hx, float(y) - hy);
        if (d < ring + 3) set(x, y, d > ring || d < ring - u(6));
      }
    rect(int(hx) - r(4), int(hy - ring) - r(4), r(8), r(9), false);
  }
  doors_ = px_;
}

// Two doors open on Gabriel and Mary, the name between them.
void IntroPlate::draw_altarpiece(const PlateView& v) {
  const int top = r(40), bottom = std::min(r(640), h_ - 8), pw = r(300), ph = bottom - top;
  const int leaves[] = {r(36), w_ - r(36) - pw}, dove_x = w_ / 2 - r(135), dove_w = r(270), dove_h = r(190);
  const float cx = float(w_) / 2;
  const int rule = r(421), half = w_ / 2 - r(36) - pw - r(14);
  if (still_.empty()) {
    const auto arched = [](int x, int w, int y) {
      return [=](int X, int Y) {
        const float round = float(w) / 2, dx = float(X) + 0.5f - float(x) - round, dy = float(Y) - float(y) - round;
        return X >= x && X < x + w && (dy > 0 || dx * dx + dy * dy < round * round);
      };
    };
    for (int x : leaves) {
      const auto b = arched(x - 2, pw + 4, top - 2), c = arched(x - 5, pw + 10, top - 5), d = arched(x - 8, pw + 16, top - 8);
      for (int y = top - 9; y < bottom; ++y)
        for (int X = x - 9; X < x + pw + 9; ++X)
          if (d(X, y)) set(X, y, !c(X, y) || b(X, y));
      rect(x - 9, bottom, pw + 18, 1, true);
      rect(x - 9, bottom + 3, pw + 18, 1, true);
    }
    const auto leaf = arched(0, pw, 0);
    for (int y = 0; y < ph; ++y)
      for (int x = 0; x < pw; ++x) leaf_shape_.push_back(leaf(x, y));
    const float dove_y = u(165), dx0 = u(128), dy0 = u(82);
    for (int y = 0; y < dove_h; ++y)
      for (int x = 0; x < dove_w; ++x) {
        const float ex = float(dove_x + x) - cx, ey = float(r(70) + y) - dove_y;
        dove_shape_.push_back(std::hypot(ex / dx0, ey / dy0) < 1 - 0.12f * scatter(int(std::lround(std::atan2(ey, ex) * 40)) + 500));
      }
    rect(int(cx) - r(120), rule, r(240), 1, true);
    rect(int(cx) - r(120), rule + 3, r(240), 1, true);
    still_ = px_;
  }
  px_ = still_;
  const auto in = [](const std::vector<uint8_t>& shape, int x, int y, int w) {
    return [&shape, x, y, w](int X, int Y) { return shape[size_t(Y - y) * size_t(w) + size_t(X - x)] != 0; };
  };
  art(0, 292, 672, 252 / float(pw), leaves[0], top, pw, ph, in(leaf_shape_, leaves[0], top, pw));
  art(1, 553, 662, 211.7f / float(pw), leaves[1], top, pw, ph, in(leaf_shape_, leaves[1], top, pw));
  art(2, 545, 690, 0.5f / unit_, dove_x, r(70), dove_w, dove_h, in(dove_shape_, dove_x, r(70), dove_w));
  const int k = std::max(1, int(u(4.02f)));
  name(int(cx) - javil_wordmark().width() * k / 2, r(284), k, true);
  say(v, {int(cx) - half, rule + r(9), int(cx) + half, r(560)}, std::max(1, int(u(2.05f))), true, Align::Centre, Stand::Middle, true);
  onward(v, kWideW / 2, 568, 240, 58);

  const float open = ease_in_out(share(v.s, 0.5, 1.9));
  if (open < 1) {
    const int leaf = w_ / 2, now = int(std::lround(float(leaf) * (1 - open)));
    std::vector<int> from(size_t(std::max(now, 0)));
    for (int i = 0; i < now; ++i) from[size_t(i)] = std::min(i * leaf / now, leaf - 1);
    for (int y = 0; y < h_; ++y) {
      const size_t row = size_t(y) * size_t(w_);
      const uint8_t *door = &doors_[row], *last = door + w_ - 1;
      uint8_t *l = &px_[row], *right = l + w_ - 1;
      for (int i = 0; i < now; ++i) {
        l[i] = i < now - 2 && door[from[size_t(i)]];
        right[-i] = i < now - 2 && last[-from[size_t(i)]];
      }
    }
  }
  frame(0, 0, w_, h_, true, 2);
}

// Close on the two of them: the words unroll from Gabriel to Mary.
void IntroPlate::draw_spoken(const PlateView& v) {
  const float p = ease_in_out(share(v.s, 0, 2.6)), step = (0.60f + (0.50f - 0.60f) * p) * kWideW / float(w_);
  art(0, 232 + 30 * p, 640 + 15 * p, step, 0, 0, w_, h_);

  const GabrielQuote& q = quote_of(v);
  const bool first = v.quote_s > v.s;
  const float unroll = first ? share(v.s, 0.3, 2.1) : share(v.quote_s, 0, 1.2), spoken = first ? share(v.s, 0.5, 2.0) : share(v.quote_s, 0.1, 1.2);
  const FittedText f = fit_text(q.text, w_ - r(150), r(56), std::max(1, int(u(2.05f))), false);
  const int half = f.h / 2 + r(13), len = f.w + r(64), left = (w_ - len) / 2, mid = half + r(20);
  words_ = {left, mid - half - r(8), left + len, mid + half + r(8)};
  const auto wave = [&](int x) { return mid + int(std::lround(u(9) * std::sin(float(x) / float(w_) * 2 * kPi + float(v.s) * 0.5f))); };
  const int shown = int(float(len) * unroll);
  for (int x = left; x < left + shown; ++x) {
    const int y = wave(x);
    for (int k = -half; k <= half; ++k) set(x, y + k, std::abs(k) > half - 2 || std::abs(k) == half - 5);
    for (int k = half + 1; k < half + 7; ++k)
      if (((x + k) & 1) == 0) set(x, y + k, true);
  }
  if (shown > 0)
    for (int x : {left - r(6), left + shown - r(6)}) {
      const int y = wave(x + r(6)) - half - 4, rod = r(12);
      rect(x, y, rod, 2 * half + 8, true);
      rect(x + 3, y + 3, 3, 2 * half + 2, false);
    }
  int letters = int(spoken * float(q.text.size()) + 0.5f), y0 = -f.h / 2;
  for (const std::wstring& l : f.lines) {
    int x = (w_ - int(l.size()) * kPixelFontW * f.unit) / 2;
    for (wchar_t c : l) {
      if (letters-- <= 0) break;
      letter(c, x, wave(x) + y0, f.unit, true);
      x += kPixelFontW * f.unit;
    }
    y0 += f.line_h;
  }
  // The verse hangs from its far end.
  const auto verse = [&] {
    const int k = std::max(1, r(1)), w = int(q.ref.size()) * kPixelFontW * k + r(20), h = 14 * k + r(8), x = left + len - w - r(24);
    const int y = wave(x + w / 2) + half + r(9);
    rect(x, y, w, h, false);
    frame(x, y, w, h, true);
    line(q.ref, x + r(10), y + r(4) + k, k, true);
  };
  first ? fade(v.s, 2.3, 0.5, verse) : fade(v.quote_s, 1.1, 0.4, verse);

  fade(v.s, 1.9, 0.8, [&] {
    const PixelWord& name = javil_wordmark();
    const int k = std::max(1, int(u(5.03f))), w = name.width() * k + r(40), h = name.rows * k + r(20), x = r(24), y = h_ - r(24) - h;
    trim(x, y, w, h, true);
    this->name(x + r(20), y + r(10), k, true);
  });
  fade(v.s, 2.5, 0.5, [&] { onward(v, 891, 596, 250, 60); });
  edge();
}

// A page writes itself: a great J, the words, the picture, and a border of all the symbols.
void IntroPlate::draw_manuscript(const PlateView& v) {
  const float pace = u(37.2f);
  const int big = std::max(1, int(pace / 31)), size = pace < 31 ? kSymbolSmall : kSymbol * big, in = r(24) + (r(29) - size) / 2;
  const float across = float(w_ - 2 * in - size) / 15, down = float(h_ - 2 * in - size) / 22;
  const int all = 2 * 15 + 2 * 22, done = int(share(v.s, 0, 2.3) * float(all) + 0.01f);
  for (int i = 0; i < done; ++i) {
    const int col = i < 15 ? i : i < 37 ? 15 : i < 52 ? 52 - i : 0, row = i < 15 ? 0 : i < 37 ? i - 15 : i < 52 ? 22 : 74 - i;
    const int x = in + int(std::lround(float(col) * across)), y = in + int(std::lround(float(row) * down));
    size == kSymbolSmall ? small_symbol(i % kSymbolCount, x, y, true) : symbol(i % kSymbolCount, x, y, big, true);
  }
  frame(r(14), r(14), w_ - 2 * r(14), h_ - 2 * r(14), true);
  frame(r(62), r(62), w_ - 2 * r(62), h_ - 2 * r(62), true);
  frame(r(62) + 3, r(62) + 3, w_ - 2 * r(62) - 6, h_ - 2 * r(62) - 6, true);

  const PixelWord& name = javil_wordmark();
  constexpr int kJ = 21;  // the J's columns; the other letters start at the next
  const int l = r(80), rr = w_ - r(80), top = r(80), jw = r(232), jh = r(312);
  const int k = std::max(1, std::min((jw - r(18)) / kJ, (jh - r(18)) / name.rows));
  fade(v.s, 0.3, 0.8, [&] {
    trim(l, top, jw, jh, true);
    art(0, 215, 150, 270.0f / float(jw - 18), l + 9, top + 9, jw - 18, jh - 18);
  });
  fade(v.s, 0.9, 0.5, [&] { this->name(l + (jw - kJ * k) / 2, top + (jh - name.rows * k) / 2, k, true, std::max(3, r(8)), 0, kJ); });
  const int tx = l + jw + r(14), nk = std::max(1, std::min(int(u(4.02f)), (rr - tx) / (name.width() - kJ - 1)));
  this->name(tx, r(112), nk, true, 0, kJ + 1, kJ + 1 + int(std::ceil(share(v.s, 1.0, 0.8) * float(name.width() - kJ - 1))));
  const bool first = v.quote_s > v.s;
  const float written = first ? share(v.s, 1.2, 1.2) : share(v.quote_s, 0, 1.2);
  PlateView now = v;
  now.quote_s = 1e6;  // they are written, not faded in
  say(now, {tx, r(252), rr, top + jh}, std::max(1, int(u(2.05f))), true, Align::Left, Stand::Top, false,
      int(written * float(quote_of(v).text.size()) + 0.5f));

  const int pt = r(412), pb = r(716), shown = int(float(rr - l) * ease_in_out(share(v.s, 1.5, 1)));
  if (shown > 0) {
    art(1, 238, 690, 550.0f / float(rr - l), l, pt, rr - l, pb - pt, [&](int x, int) { return x < l + shown; });
    frame(l, pt, rr - l, pb - pt, true);
    frame(l - 3, pt - 3, rr - l + 6, pb - pt + 6, true);
  }
  fade(v.s, 2.5, 0.5, [&] {
    const int rk = std::max(1, int(u(2.05f)));
    const float was = a_;
    a_ *= words_in(v);
    line(quote_of(v).ref, l + r(4), r(774) - 7 * rk, rk, true);
    a_ = was;
    onward(v, 452, 740, 216, 66);
  });
}

// `t` seconds after Onward: the name goes on from where it is, grows and comes to rest in the middle. The picture grows and
// moves with it as if they were one, and dissolves, its borders first, so that they are never seen to come in.
void IntroPlate::leave(double t) {
  const PixelWord& word = javil_wordmark();
  const uint8_t ink = name_ink_, ground = !name_ink_;
  if (name_.empty()) name_.push_back({w_ / 2 - word.width() / 2, h_ / 2 - word.rows / 2, 1, 0, word.width()});
  float l = 1e9f, top = 1e9f, rr = 0, b = 0;
  for (const NamePart& p : name_) {
    l = std::min(l, float(p.x)), rr = std::max(rr, float(p.x + (p.to - p.from) * p.k));
    top = std::min(top, float(p.y)), b = std::max(b, float(p.y + word.rows * p.k));
  }
  const float wide = std::max((plate_is_wide(scene_) ? 0.62f : 0.86f) * float(w_), rr - l), unit = wide / float(word.width());
  const ZoomState z = zoom_state(std::llround(t * 1000), wide / (rr - l));
  const float cx = (l + rr) / 2, cy = (top + b) / 2;
  const float mx = cx + (float(w_) / 2 - cx) * z.travel, my = cy + (float(h_) / 2 - cy) * z.travel;

  // Steps of 1/64: it goes as evenly as the name moves.
  const auto fine = [](int x, int y) {
    constexpr int kCoarse[2][2] = {{0, 2}, {3, 1}};
    return bayer_threshold(x, y) + (float(kCoarse[(y >> 2) & 1][(x >> 2) & 1]) - 1.5f) / 64;
  };
  const float soft = u(110), borders = unit1(z.travel * 25), finer = unit1(z.dissolve * 8);
  const auto spot = [&](int v, float to, float from, int most) {  // where it comes from, and how far it is gone there
    const int at = int(std::floor((float(v) + 0.5f - to) / z.scale + from));
    const float gone = at < 0 || at >= most ? 1.0f : (1 - unit1(float(std::min(at, most - 1 - at)) / soft)) * borders;
    return std::pair{std::clamp(at, 0, most - 1), std::max(gone, z.dissolve)};
  };
  std::vector<std::pair<int, float>> across(static_cast<size_t>(w_));
  for (int x = 0; x < w_; ++x) across[size_t(x)] = spot(x, mx, cx, w_);
  for (int y = 0; y < h_; ++y) {
    uint8_t* out = &px_[size_t(y) * size_t(w_)];
    const auto [from, gone] = spot(y, my, cy, h_);
    if (gone >= 1) {
      std::fill(out, out + w_, ground);
      continue;
    }
    const uint8_t* was = &left_[size_t(from) * size_t(w_)];
    float stays[8];
    for (int i = 0; i < 8; ++i) stays[i] = bayer_threshold(i, y) + (fine(i, y) - bayer_threshold(i, y)) * finer;
    if (!glow_.empty()) {
      const float* glow = &glow_[size_t(from) * size_t(w_)];
      for (int x = 0; x < w_; ++x) {
        const auto& [at, g] = across[size_t(x)];
        out[x] = glow[at] * (1 - std::max(g, gone)) < 1 - stays[x & 7];
      }
      continue;
    }
    for (int x = 0; x < w_; ++x) {
      const auto& [at, g] = across[size_t(x)];
      out[x] = std::max(g, gone) < stays[x & 7] ? was[at] : ground;
    }
  }

  const float e = z.travel, last = share(t, kPlateMelt + kPlateAlone, kPlateGone);
  for (const NamePart& p : name_) {
    const float k = float(p.k) + (unit - float(p.k)) * e;
    const float x0 = float(p.x) + ((float(w_) - wide) / 2 + float(p.from) * unit - float(p.x)) * e;
    const float y0 = float(p.y) + ((float(h_) - float(word.rows) * unit) / 2 - float(p.y)) * e;
    const int x1 = std::min(w_, int(std::ceil(x0 + float(p.to - p.from) * k))), y1 = std::min(h_, int(std::ceil(y0 + float(word.rows) * k)));
    for (int y = std::max(0, int(y0)); y < y1; ++y) {
      const int row = int(std::floor((float(y) + 0.5f - y0) / k));
      if (row < 0 || row >= word.rows) continue;
      for (int x = std::max(0, int(x0)); x < x1; ++x) {
        const int col = p.from + int(std::floor((float(x) + 0.5f - x0) / k));
        if (col >= p.from && col < p.to && word.at(col, row) && last < fine(x, y)) px_[size_t(y) * size_t(w_) + size_t(x)] = ink;
      }
    }
  }
}

const std::vector<uint8_t>& IntroPlate::draw(const PlateView& v) {
  if (v.out_s >= 0 && !left_.empty()) {
    leave(v.out_s);
    return px_;
  }
  left_.clear();
  name_.clear();
  a_ = 1;
  button_ = words_ = {};
  std::fill(px_.begin(), px_.end(), uint8_t(0));
  switch (scene_) {
    case IntroScene::Press: draw_press(v); break;
    case IntroScene::Light: draw_light(v); break;
    case IntroScene::Altarpiece: draw_altarpiece(v); break;
    case IntroScene::Spoken: draw_spoken(v); break;
    case IntroScene::Manuscript: draw_manuscript(v); break;
    default: draw_arch(v); break;
  }
  if (v.out_s >= 0) {
    left_ = px_;
    if (!glow_.empty()) {
      std::vector<uint8_t> over[2];
      for (bare_ = 0; bare_ < 2; ++bare_) {
        name_.clear();
        draw_light(v);
        over[bare_] = px_;
      }
      bare_ = -1;
      for (size_t i = 0; i < glow_.size(); ++i)
        if (over[0][i] == over[1][i]) glow_[i] = over[0][i] ? 0.0f : 1.0f;
    }
    for (const NamePart& p : name_)  // without its letters, as they leave it
      for (int y = 0; y < javil_wordmark().rows * p.k; ++y)
        for (int x = 0; x < (p.to - p.from) * p.k; ++x) {
          const int X = p.x + x, Y = p.y + y;
          if (X < 0 || Y < 0 || X >= w_ || Y >= h_ || !javil_wordmark().at(p.from + x / p.k, y / p.k)) continue;
          const size_t at = size_t(Y) * size_t(w_) + size_t(X);
          left_[at] = !name_ink_;
          if (!glow_.empty()) glow_[at] = 0;
        }
    leave(v.out_s);
  }
  return px_;
}

}  // namespace javil
