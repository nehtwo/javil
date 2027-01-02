#include "check.h"
#include "core/session_spans.h"

using namespace javil;

static constexpr Verdict kDrop{Fate::Drop, 0, -1}, kWait{Fate::Wait, 0, -1};

TEST(session_spans_one_game) {
  GameSpans s;
  s.known_until(5000);
  CHECK(s.judge(0, 300) == kDrop);  // nothing was filmed but the desktop
  CHECK(s.judge(5000, 5300) == kWait);
  GameSpans g;
  g.open(7, 1000);
  g.known_until(5000);
  CHECK(g.judge(900, 1200) == kDrop);
  CHECK(g.judge(1000, 1300) == (Verdict{Fate::Keep, 7, 0}));
  CHECK(g.judge(4900, 5100) == kWait);
  g.close(4000);
  CHECK(g.judge(3900, 4100) == kDrop);
  CHECK(g.judge(3700, 4000) == (Verdict{Fate::Keep, 7, 0}));
  g.open(7, 9000);
  g.known_until(9500);
  CHECK(g.judge(8900, 9200) == kDrop);
  CHECK(g.judge(9000, 9300) == (Verdict{Fate::Keep, 7, 1}));
  g.open(8, 20000);  // straight from one game to the next
  g.known_until(30000);
  CHECK(g.judge(19000, 20000) == (Verdict{Fate::Keep, 7, 1}));
  CHECK(g.judge(19900, 20100) == kDrop);
  CHECK(g.judge(20000, 20300) == (Verdict{Fate::Keep, 8, 2}));
}
TEST(session_spans_not_certain_yet) {
  GameSpans s;
  s.open(7, 1000);
  s.known_until(1200);
  CHECK(s.judge(1000, 1300) == kWait);
  CHECK(s.judge(900, 1300) == kDrop);  // it began too early whatever comes
  s.known_until(1000);
  CHECK(s.judge(1000, 1200) == (Verdict{Fate::Keep, 7, 0}));
}
TEST(session_spans_closed_before_it_opened) {
  GameSpans s;
  s.close(50);
  s.open(7, 1000);
  s.close(900);
  s.known_until(5000);
  CHECK(s.judge(1000, 1000) == kDrop);
  CHECK(s.judge(900, 1000) == kDrop);
  CHECK(s.judge(1000, 1300) == kDrop);
}
