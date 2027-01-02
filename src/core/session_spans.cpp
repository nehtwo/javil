#include "core/session_spans.h"

#include <algorithm>

namespace javil {

void GameSpans::open(uint32_t pid, int64_t at) {
  close(at);
  spans_.push_back({pid, at, at, true});
}

void GameSpans::close(int64_t at) {
  if (spans_.empty() || !spans_.back().open) return;
  spans_.back().open = false;
  spans_.back().to = std::max(at, spans_.back().from);
}

void GameSpans::known_until(int64_t at) { known_ = std::max(known_, at); }

Verdict GameSpans::judge(int64_t from, int64_t to) const {
  for (size_t i = spans_.size(); i-- > 0;) {
    const Span& s = spans_[i];
    if (from < s.from) continue;
    if (s.open && to > known_) return {Fate::Wait, 0, -1};
    if (s.open || (to <= s.to && from < s.to)) return {Fate::Keep, s.pid, int(i)};
    if (from < s.to) return {Fate::Drop, 0, -1};
    break;
  }
  const bool later = !spans_.empty() && spans_.back().from > from;  // it began outside, whatever comes
  return {from >= known_ && !later ? Fate::Wait : Fate::Drop, 0, -1};
}

bool GameSpans::over(uint32_t pid, int span, int closed, int64_t at) const {
  const int n = int(spans_.size());
  for (int i = span + 1; i < n && spans_[size_t(i)].from <= at; ++i)
    if (spans_[size_t(i)].pid != pid) return true;
  if (closed <= span || closed > n) return false;
  const Span& last = spans_[size_t(closed) - 1];
  return !last.open && last.to <= at;
}

}  // namespace javil
