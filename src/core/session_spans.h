#pragma once
// Which of replay's fragments show a game and nothing else. AUTO films the desktop while another window is in front, and
// a session must never hold any of that.
#include <cstdint>
#include <vector>

namespace javil {

enum class Fate { Wait, Keep, Drop };
struct Verdict {
  Fate fate;
  uint32_t pid;  // the game's, and how many times one was filmed before; 0 and -1 unless kept
  int span;
  bool operator==(const Verdict&) const = default;
};

class GameSpans {  // all times: ms in replay's stream
 public:
  void open(uint32_t pid, int64_t at);
  void close(int64_t at);        // does nothing when none is open
  void known_until(int64_t at);  // what is filmed is certain up to here; an earlier time changes nothing
  // For a fragment whose pictures and sounds are all within [from, to).
  Verdict judge(int64_t from, int64_t to) const;
  // Whether a session of `pid` that has nothing after the stretch `span` is over by `at`: another game is filmed, or its
  // process ended before the stretch `closed` (-1: it has not) and every stretch until then is behind.
  bool over(uint32_t pid, int span, int closed, int64_t at) const;

 private:
  struct Span {
    uint32_t pid;
    int64_t from, to;
    bool open;
  };
  std::vector<Span> spans_;  // in order
  int64_t known_ = 0;
};

inline constexpr int64_t kSpanMarginMs = 200;  // the caller opens this much late and closes this much early

}  // namespace javil
