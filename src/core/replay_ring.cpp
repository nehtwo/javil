#include "core/replay_ring.h"

#include <utility>

namespace javil {

uint64_t ReplayPiece::video_total() const {
  uint64_t t = 0;
  for (uint64_t d : video_dur) t += d;
  return t;
}
static void add_tracks(std::vector<uint64_t>& total, const std::vector<uint64_t>& d) {
  if (total.size() < d.size()) total.resize(d.size(), 0);
  for (size_t i = 0; i < d.size(); ++i) total[i] += d[i];
}

std::vector<uint64_t> ReplayPiece::audio_total() const {
  std::vector<uint64_t> t;
  for (const auto& d : audio_dur) add_tracks(t, d);
  return t;
}

ReplayRing::ReplayRing(uint32_t video_timescale, uint64_t keep_video_units, uint64_t piece_video_units)
    : timescale_(video_timescale), keep_(keep_video_units), piece_(piece_video_units) {}

bool ReplayRing::add_fragment(uint64_t offset, uint64_t bytes, uint64_t video_dur, const std::vector<uint64_t>& audio_dur) {
  bool opened = pieces_.empty() || pieces_.back().video_total() >= piece_;
  if (opened) {
    pieces_.emplace_back();
    pieces_.back().start = offset;
  }
  ReplayPiece& p = pieces_.back();
  p.bytes += bytes;
  p.video_dur.push_back(video_dur);
  p.audio_dur.push_back(audio_dur);
  p.frag_offset.push_back(offset);
  p.frag_bytes.push_back(bytes);
  return opened;
}

std::vector<ReplayPiece> ReplayRing::evict() {
  std::vector<ReplayPiece> out;
  if (held_) return out;
  // Sum of the pieces after the oldest, excluding the live (last) one.
  uint64_t rest = 0;
  for (size_t i = 1; i + 1 < pieces_.size(); ++i) rest += pieces_[i].video_total();
  while (pieces_.size() > 1 && rest >= keep_) {
    ReplayPiece& oldest = pieces_.front();
    evicted_video_ += oldest.video_total();
    add_tracks(evicted_audio_, oldest.audio_total());
    out.push_back(std::move(oldest));
    pieces_.pop_front();
    // The new oldest no longer counts as "the rest".
    if (pieces_.size() >= 2) rest -= pieces_.front().video_total();
    else rest = 0;
  }
  return out;
}

std::optional<ReplayPiece> ReplayRing::evict_oldest() {
  if (held_ || pieces_.size() < 2) return std::nullopt;
  ReplayPiece oldest = std::move(pieces_.front());
  pieces_.pop_front();
  evicted_video_ += oldest.video_total();
  add_tracks(evicted_audio_, oldest.audio_total());
  return oldest;
}

void ReplayRing::drop_last_fragment() {
  if (pieces_.empty()) return;
  ReplayPiece& p = pieces_.back();
  if (!p.frag_bytes.empty()) {
    p.bytes -= p.frag_bytes.back();
    p.video_dur.pop_back();
    p.audio_dur.pop_back();
    p.frag_offset.pop_back();
    p.frag_bytes.pop_back();
  }
  if (p.frag_bytes.empty()) pieces_.pop_back();
}

void ReplayRing::hold(bool on) { held_ = on; }

ReplayCut plan_cut(const ReplayRing& ring, uint64_t want_video_units, uint64_t stream_video_before_first_piece,
                   const std::vector<uint64_t>& stream_audio_before_first_piece) {
  ReplayCut cut;
  const auto& pieces = ring.pieces();
  if (pieces.empty() || pieces.back().frag_offset.empty()) return cut;
  const ReplayPiece& last = pieces.back();
  cut.end_offset = last.frag_offset.back() + last.frag_bytes.back();

  // Walk back from the end until the covered video time reaches want_video_units.
  size_t sp = 0, sf = 0;  // start piece, start fragment (defaults: the oldest kept fragment)
  uint64_t covered = 0;
  bool found = false;
  for (size_t pi = pieces.size(); pi-- > 0 && !found;) {
    const ReplayPiece& p = pieces[pi];
    for (size_t fi = p.video_dur.size(); fi-- > 0;) {
      covered += p.video_dur[fi];
      if (covered >= want_video_units) {
        sp = pi;
        sf = fi;
        found = true;
        break;
      }
    }
  }
  cut.first_piece = sp;
  cut.start_offset = pieces[sp].frag_offset[sf];
  cut.skipped_video = stream_video_before_first_piece;
  cut.skipped_audio = stream_audio_before_first_piece;
  for (size_t pi = 0; pi <= sp; ++pi) {
    const ReplayPiece& p = pieces[pi];
    size_t n = pi == sp ? sf : p.video_dur.size();
    for (size_t fi = 0; fi < n; ++fi) {
      cut.skipped_video += p.video_dur[fi];
      add_tracks(cut.skipped_audio, p.audio_dur[fi]);
    }
  }
  return cut;
}

int64_t clip_start(const std::vector<int64_t>& idr_times, int64_t end, int64_t target) {
  if (idr_times.empty()) return -1;
  if (target < 0 || target > end - idr_times.front()) return idr_times.front();
  const int64_t latest = end - target;
  int64_t start = idr_times.front();
  for (int64_t t : idr_times) {
    if (t > latest) break;
    start = t;
  }
  return start;
}

}  // namespace javil
