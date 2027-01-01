#include "core/art_motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace javil {
namespace {

constexpr int kMapW = 905, kMapH = 1280;
constexpr RectI kB = ArtMotion::kBox;
constexpr int kBoxW = kB.r - kB.l, kBoxH = kB.b - kB.t;
constexpr float kGrowSeconds = 1.5f;

struct Pt {
  float x, y;
};
using Shape = std::span<const Pt>;

// The figures' outlines.
constexpr Pt kNearWing[] = {{243, 712}, {256, 710}, {300, 752}, {345, 790}, {378, 830}, {384, 868}, {415, 885},
                            {440, 890}, {425, 925}, {395, 965}, {352, 1000}, {322, 998}, {310, 930}, {300, 880},
                            {278, 830}, {262, 790}, {243, 752}};
constexpr Pt kFarWing[] = {{329, 686}, {340, 688}, {375, 735}, {420, 790}, {440, 800}, {425, 840},
                           {400, 850}, {384, 820}, {356, 792}, {330, 755}, {318, 712}};
constexpr Pt kLeftTree[] = {{248, 641}, {316, 641}, {312, 690}, {306, 728}, {300, 760}, {278, 750}, {270, 715}, {250, 690}};
constexpr Pt kTree[] = {{402, 735}, {412, 712}, {428, 709}, {443, 718}, {449, 750}, {440, 785}, {434, 815}, {420, 815}, {412, 780}};
constexpr Pt kBush[] = {{436, 780}, {455, 778}, {470, 790}, {480, 815}, {470, 828}, {440, 825}};
constexpr Pt kHand[] = {{517, 925}, {532, 920}, {564, 926}, {564, 933}, {552, 948}, {530, 947}, {515, 945}};
constexpr Pt kDoveLeft[] = {{562, 708}, {576, 717}, {600, 735}, {607, 748}, {604, 778}, {585, 776}, {572, 758}};
constexpr Pt kDoveRight[] = {{626, 752}, {622, 742}, {632, 738}, {652, 746}, {682, 738}, {668, 754}, {645, 772}, {630, 774}};
constexpr Pt kDove[] = {{562, 708}, {576, 717}, {604, 742}, {628, 736}, {652, 746}, {682, 738},
                        {668, 754}, {640, 776}, {612, 786}, {585, 778}, {572, 758}};
constexpr Pt kHead[] = {{606, 812}, {622, 803}, {642, 808}, {654, 830}, {668, 856}, {690, 872}, {690, 886},
                        {664, 880}, {650, 874}, {632, 878}, {612, 860}, {606, 840}};
constexpr Pt kArms[] = {{604, 905}, {622, 900}, {640, 912}, {668, 900}, {676, 912}, {655, 935}, {628, 950}, {590, 952}, {586, 936}, {605, 928}};
constexpr Pt kLunette[] = {{262, 610}, {290, 575}, {325, 556}, {365, 550}, {405, 553}, {450, 575}, {485, 612}};
constexpr Pt kLunetteFigure[] = {{372, 617}, {380, 590}, {390, 560}, {402, 560}, {418, 578}, {432, 605}, {430, 617}};

// The open sky, whose clouds drift by: a strip of it that repeats.
constexpr RectI kSky{300, 643, 496, 721};
constexpr int kStripX = 312, kStripW = 176;
constexpr float kDrift = 4.5f;  // map px a second

constexpr Pt kDoveHeart{617, 754};
constexpr float kHaloReach = 104;

float smooth(float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  return x * x * (3 - 2 * x);
}

bool inside(Shape s, float x, float y) {
  bool in = false;
  for (size_t i = 0, j = s.size() - 1; i < s.size(); j = i++)
    if ((s[i].y > y) != (s[j].y > y) && x < (s[j].x - s[i].x) * (y - s[i].y) / (s[j].y - s[i].y) + s[i].x) in = !in;
  return in;
}

float away(Shape s, float x, float y) {  // from its outline
  float least = 1e9f;
  for (size_t i = 0, j = s.size() - 1; i < s.size(); j = i++) {
    const float vx = s[i].x - s[j].x, vy = s[i].y - s[j].y;
    const float t = std::clamp(((x - s[j].x) * vx + (y - s[j].y) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
    least = std::min(least, std::hypot(x - s[j].x - t * vx, y - s[j].y - t * vy));
  }
  return least;
}

float weight(Shape s, float falloff, float x, float y) { return inside(s, x, y) ? 1.0f : smooth(1 - away(s, x, y) / falloff); }

// The walls, the beam, the curtain and the canopy: nothing is bent across their edges.
uint8_t place_of(int x, int y) {
  if (x < 243) return 0;
  if (y < 620) return 2;
  if (y < 641) return 0;
  if (y < 713 && x >= 562) return 0;
  if (y < 870 && x > 499 && x < 562) return 4;
  if (y < 800 && x >= 562) return 3;
  return 1;
}

int at_box(int x, int y) { return (y - kB.t) * kBoxW + x - kB.l; }

// How far along each movement is.
struct Beat {
  float t, near_wing, far_wing, hand, head, dove, dove_in;
  Pt arms;
  explicit Beat(float s)
      : t(s),
        near_wing(.022f * std::sin(s * 1.05f) + .004f * std::sin(s * 2.3f)),
        far_wing(.026f * std::sin(s * 1.05f - .7f)),
        hand(.055f * std::sin(s * .9f) + .02f * std::sin(s * 2.1f + 1)),
        head(.042f * std::sin(s * .8f)),
        dove(6.5f * std::sin(s * 2.6f)),
        dove_in(2 * std::sin(s * 2.6f + .6f)),
        arms{.8f * std::sin(s * .8f + .8f), 1.9f * std::sin(s * .8f + .4f)} {}
};

// Turned about a joint by `angle`, all of it from `reach` out.
Pt turned(Pt joint, float reach, float angle, float x, float y) {
  const float k = angle * smooth(std::hypot(x - joint.x, y - joint.y) / reach);
  return {-(y - joint.y) * k, (x - joint.x) * k};
}

struct Figure {
  Shape shape;
  float falloff;
  Pt (*move)(float x, float y, const Beat& b);
};
const Figure kFigures[] = {
    {kNearWing, 8, [](float x, float y, const Beat& b) { return turned({415, 895}, 150, b.near_wing, x, y); }},
    {kFarWing, 8, [](float x, float y, const Beat& b) { return turned({412, 840}, 120, b.far_wing, x, y); }},
    {kHand, 9, [](float x, float y, const Beat& b) { return turned({512, 938}, 30, b.hand, x, y); }},
    {kDoveLeft, 8, [](float x, float, const Beat& b) {
       const float k = smooth((610 - x) / 50);
       return Pt{k * b.dove_in, k * b.dove};
     }},
    {kDoveRight, 8, [](float x, float, const Beat& b) {
       const float k = smooth((x - 624) / 52);
       return Pt{-k * b.dove_in, k * b.dove};
     }},
    {kHead, 13, [](float x, float y, const Beat& b) { return turned({652, 884}, 40, b.head, x, y); }},
    {kArms, 11, [](float, float, const Beat& b) { return b.arms; }},
    {kLeftTree, 7, [](float x, float y, const Beat& b) {
       const float k = smooth((762 - y) / 110);
       return Pt{k * (3.2f * std::sin(b.t * .95f) + 1.1f * std::sin(b.t * 2.2f + y * .05f)), .8f * k * std::sin(b.t * 1.9f + x * .11f)};
     }},
    {kTree, 7, [](float x, float y, const Beat& b) {
       const float k = smooth((815 - y) / 95);
       return Pt{k * (3.6f * std::sin(b.t * .95f - .6f) + 1.1f * std::sin(b.t * 2.3f + y * .06f)), .8f * k * std::sin(b.t * 2 + x * .12f)};
     }},
    {kBush, 6, [](float, float y, const Beat& b) { return Pt{smooth((828 - y) / 45) * 1.8f * std::sin(b.t * 1.1f - 1), 0}; }},
};

}  // namespace

struct ArtMotion::Plan {
  struct Part {  // of a figure: a pixel and how much of the movement it takes
    int at, figure;
    float x, y, k;
  };
  struct Cloud {
    int at;
    float k;
  };
  struct Ray {
    int at;
    float k, bend, ux, uy, angle, r;
  };
  std::vector<Part> parts;
  std::vector<Cloud> lunette;
  std::vector<Ray> halo;
  std::vector<int> moving;  // every pixel that may change
  std::vector<uint8_t> place, solid;  // solid: what stands before the sky, or is none of it
  std::vector<float> strip;           // the clouds alone
  std::vector<Pt> by;                 // this moment's bend
};

ArtMotion::~ArtMotion() = default;

ArtMotion::ArtMotion(const ToneMap& t) : map_(t) {
  if (t.w != kMapW || t.h != kMapH) return;
  const size_t n = size_t(kBoxW) * size_t(kBoxH);
  still_.resize(n);
  for (int y = kB.t; y < kB.b; ++y)
    for (int x = kB.l; x < kB.r; ++x) still_[size_t(at_box(x, y))] = float(t.tone(x, y)) / 15.0f;
  now_ = still_;
  plan_ = std::make_unique<Plan>();
  Plan& p = *plan_;
  p.by.resize(n);
  p.place.resize(n);
  p.solid.assign(n, 1);
  std::vector<uint8_t> moves(n, 0);

  for (int i = 0; i < int(std::size(kFigures)); ++i) {
    const Figure& f = kFigures[i];
    float l = 1e9f, tp = 1e9f, r = 0, b = 0;
    for (Pt q : f.shape) l = std::min(l, q.x), tp = std::min(tp, q.y), r = std::max(r, q.x), b = std::max(b, q.y);
    const int reach = int(f.falloff) + 1;
    for (int y = std::max(kB.t, int(tp) - reach); y < std::min(kB.b, int(b) + reach + 1); ++y)
      for (int x = std::max(kB.l, int(l) - reach); x < std::min(kB.r, int(r) + reach + 1); ++x) {
        const float fx = float(x), fy = float(y);
        float k = weight(f.shape, f.falloff, fx, fy);
        // The near wing takes less of what is right behind it along.
        if (i == 0 && k < 1 && (inside(kFarWing, fx, fy) || inside(kLeftTree, fx, fy))) k = smooth(1 - away(f.shape, fx, fy) / 4);
        if (k <= .002f || (x < 243 && y > 640)) continue;
        p.parts.push_back({at_box(x, y), i, fx, fy, k});
        moves[size_t(at_box(x, y))] = 1;
      }
  }
  for (int y = kB.t; y < kB.b; ++y)
    for (int x = kB.l; x < kB.r; ++x) p.place[size_t(at_box(x, y))] = place_of(x, y);

  const auto before = [](Shape s, float x, float y, float room) { return inside(s, x, y) || away(s, x, y) < room; };
  for (int y = kSky.t; y < kSky.b; ++y)
    for (int x = kSky.l; x < kSky.r; ++x) {
      const float fx = float(x), fy = float(y);
      if ((x > 486 && y > 664) || before(kFarWing, fx, fy, 3) || before(kTree, fx, fy, 2) || before(kLeftTree, fx, fy, 2)) continue;
      p.solid[size_t(at_box(x, y))] = 0;
      moves[size_t(at_box(x, y))] = 1;
    }
  p.strip.assign(size_t(kStripW) * size_t(kSky.h()), 0);
  for (int y = kSky.t; y < kSky.b; ++y)
    for (int i = 0; i < kStripW; ++i) {
      const int x = kStripX + i;
      if (p.solid[size_t(at_box(x, y))]) continue;
      const float fx = float(x), fy = float(y);
      const float seam = std::min({1.0f, float(i) / 22, float(kStripW - 1 - i) / 22});
      const float clear = std::min({1.0f, away(kFarWing, fx, fy) / 12, away(kTree, fx, fy) / 10});
      p.strip[size_t((y - kSky.t) * kStripW + i)] = still_[size_t(at_box(x, y))] * smooth(seam) * smooth(clear);
    }
  for (int y = 548; y < 614; ++y)
    for (int x = 262; x < 486; ++x) {
      const float fx = float(x), fy = float(y);
      if (!inside(kLunette, fx, fy) || inside(kLunetteFigure, fx, fy)) continue;
      const float k = smooth((away(kLunette, fx, fy) - 1) / 9) * smooth(away(kLunetteFigure, fx, fy) / 10);
      if (k <= 0) continue;
      p.lunette.push_back({at_box(x, y), k});
      moves[size_t(at_box(x, y))] = 1;
    }
  for (int y = 714; y < 800; ++y)
    for (int x = 563; x < 724; ++x) {
      const float fx = float(x), fy = float(y), dx = fx - kDoveHeart.x, dy = fy - kDoveHeart.y;
      const float r = std::hypot(dx, dy * 1.15f);
      if (r > kHaloReach || inside(kDove, fx, fy)) continue;
      const float near_dove = away(kDove, fx, fy);
      const float k = smooth(near_dove / 9) * smooth((kHaloReach - r) / 25) * smooth((799 - fy) / 12) * smooth((fy - 713) / 8) *
                      smooth((fx - 562) / 8);
      if (k <= 0) continue;
      // The rays bend less beside the wings, which would show it.
      p.halo.push_back({at_box(x, y), k, k * smooth(near_dove / 18), dx / r, dy / r, std::atan2(dy, dx), r});
      moves[size_t(at_box(x, y))] = 1;
    }
  for (size_t i = 0; i < n; ++i)
    if (moves[i]) p.moving.push_back(int(i));
}

void ArtMotion::at(double seconds) {
  if (!plan_ || seconds == at_) return;
  at_ = seconds;
  Plan& p = *plan_;
  const float t = float(seconds), grown = smooth(t / kGrowSeconds);
  if (grown <= 0) {
    now_ = still_;
    return;
  }
  for (int q : p.moving) p.by[size_t(q)] = {0, 0};
  const Beat beat(t);
  for (const Plan::Part& a : p.parts) {
    const Pt d = kFigures[a.figure].move(a.x, a.y, beat);
    p.by[size_t(a.at)].x += d.x * a.k;
    p.by[size_t(a.at)].y += d.y * a.k;
  }
  const float drift = 5 * std::sin(t * .35f), pulse = 2.8f * std::sin(t * 1.3f);
  for (const Plan::Cloud& c : p.lunette) p.by[size_t(c.at)].x += c.k * drift;
  for (const Plan::Ray& h : p.halo) {
    const float d = h.bend * (pulse + .5f * std::sin(t * 1.9f + h.angle * 2));
    p.by[size_t(h.at)].x += h.ux * d;
    p.by[size_t(h.at)].y += h.uy * d;
  }
  const double strip_at = std::fmod(double(t) * kDrift, double(kStripW));
  for (int q : p.moving) {
    const int bx = q % kBoxW, by = q / kBoxW, x = bx + kB.l, y = by + kB.t;
    Pt d{p.by[size_t(q)].x * grown, p.by[size_t(q)].y * grown};
    const auto from = [&] {
      return size_t(std::clamp(int(std::floor(float(by) - d.y + .5f)), 0, kBoxH - 1) * kBoxW +
                    std::clamp(int(std::floor(float(bx) - d.x + .5f)), 0, kBoxW - 1));
    };
    float v = still_[size_t(q)];
    if (d.x != 0 || d.y != 0) {
      for (int i = 0; i < 4 && p.place[from()] != p.place[size_t(q)]; ++i) d.x *= .5f, d.y *= .5f;
      const float sx = std::clamp(float(bx) - d.x, 0.0f, float(kBoxW - 1)), sy = std::clamp(float(by) - d.y, 0.0f, float(kBoxH - 1));
      const int ix = std::min(int(sx), kBoxW - 2), iy = std::min(int(sy), kBoxH - 2);
      const float fx = sx - float(ix), fy = sy - float(iy);
      const float* s = &still_[size_t(iy * kBoxW + ix)];
      v = (s[0] * (1 - fx) + s[1] * fx) * (1 - fy) + (s[kBoxW] * (1 - fx) + s[kBoxW + 1] * fx) * fy;
      // Between two pixels the tones blur; that much contrast brings the cut lines back.
      v = std::clamp((v - .5f) * (1 + .25f * grown) + .5f, 0.0f, 1.0f);
    }
    if (y >= kSky.t && y < kSky.b && x >= kSky.l && x < kSky.r && !p.solid[size_t(q)] && !p.solid[from()]) {
      double u = std::fmod(double(x - kStripX) - strip_at, double(kStripW));
      if (u < 0) u += kStripW;
      const int i = int(u) % kStripW;
      const float g = float(u - std::floor(u));
      const float* row = &p.strip[size_t((y - kSky.t) * kStripW)];
      const float cloud = row[i] * (1 - g) + row[(i + 1) % kStripW] * g;
      v += (cloud - v) * grown * (1 - smooth((float(x) - 470) / 16));  // into the still sky at its right end
    }
    now_[size_t(q)] = v;
  }
  for (const Plan::Ray& h : p.halo)
    now_[size_t(h.at)] *= 1 - grown * h.k * .45f * smooth(.5f + .5f * std::sin(h.r * .07f - t * 1.5f + .5f * std::sin(h.angle * 3)));
}

float ArtMotion::tone(int x, int y) const {
  if (!now_.empty() && x >= kB.l && x < kB.r && y >= kB.t && y < kB.b) return now_[size_t(at_box(x, y))];
  return float(map_.tone(x, y)) / 15.0f;
}

}  // namespace javil
