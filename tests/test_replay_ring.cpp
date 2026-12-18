#include <cstdint>

#include "check.h"
#include "core/replay_ring.h"

using namespace javil;

static constexpr uint32_t kTs = 60000;
static constexpr uint64_t kSec = 60000;    // video timescale 60000
static constexpr uint64_t kFrag = 18000;   // 0.3 s
static constexpr uint64_t kBytes = 1000;
static constexpr uint64_t kAud = 14400;    // 0.3 s at 48000

// Adds n fragments back to back; returns the next offset.
static uint64_t add_n(ReplayRing& r, uint64_t offset, int n) {
  for (int i = 0; i < n; ++i) {
    r.add_fragment(offset, kBytes, kFrag, {kAud});
    offset += kBytes;
  }
  return offset;
}

TEST(ring_first_fragment_starts_piece) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  CHECK(r.pieces().empty());
  CHECK(r.add_fragment(100, kBytes, kFrag, {kAud}));
  CHECK_EQ(r.pieces().size(), (size_t)1);
  CHECK_EQ(r.pieces()[0].start, (uint64_t)100);
  CHECK_EQ(r.pieces()[0].bytes, kBytes);
  CHECK_EQ(r.pieces()[0].video_total(), kFrag);
  CHECK_EQ(r.pieces()[0].audio_total().size(), (size_t)1);
  CHECK_EQ(r.pieces()[0].audio_total()[0], kAud);
}

TEST(ring_new_piece_after_piece_length) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  uint64_t off = 0;
  for (int i = 1; i <= 34; ++i) {
    bool opened = r.add_fragment(off, kBytes, kFrag, {kAud});
    off += kBytes;
    CHECK_EQ(opened, i == 1);
  }
  CHECK_EQ(r.pieces().size(), (size_t)1);
  CHECK_EQ(r.pieces()[0].video_total(), 34 * kFrag);  // 10.2 s
  CHECK(r.add_fragment(off, kBytes, kFrag, {kAud}));    // fragment 35
  CHECK_EQ(r.pieces().size(), (size_t)2);
  CHECK_EQ(r.pieces()[1].start, off);
  CHECK_EQ(r.pieces()[0].bytes, 34 * kBytes);
}

TEST(ring_evicts_when_rest_covers_keep) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  add_n(r, 0, 34 * 3);  // three full pieces, piece 2 live
  CHECK_EQ(r.pieces().size(), (size_t)3);
  CHECK(r.evict().empty());
  add_n(r, 34 * 3 * kBytes, 1);  // piece 3 opens
  CHECK_EQ(r.pieces().size(), (size_t)4);
  auto gone = r.evict();
  CHECK_EQ(gone.size(), (size_t)1);
  CHECK_EQ(gone[0].start, (uint64_t)0);
  CHECK_EQ(r.pieces().size(), (size_t)3);
  CHECK(r.evict().empty());
}

TEST(ring_never_evicts_live_piece) {
  ReplayRing r(60000, 0, 10 * kSec);  // keep nothing: everything but the live piece may go
  add_n(r, 0, 34 * 3 + 1);
  auto gone = r.evict();
  CHECK_EQ(gone.size(), (size_t)3);
  CHECK_EQ(r.pieces().size(), (size_t)1);
  CHECK(r.evict().empty());
  ReplayRing one(60000, 0, 10 * kSec);
  add_n(one, 0, 5);
  CHECK(one.evict().empty());
  CHECK_EQ(one.pieces().size(), (size_t)1);
}

TEST(ring_hold_defers_eviction) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  add_n(r, 0, 34 * 5 + 1);  // 6 pieces
  r.hold(true);
  CHECK(r.evict().empty());
  CHECK_EQ(r.pieces().size(), (size_t)6);
  r.hold(false);
  auto gone = r.evict();
  CHECK_EQ(gone.size(), (size_t)3);  // pieces 0-2; 3,4 cover 20 s, 5 live
  CHECK_EQ(r.pieces().size(), (size_t)3);
}

TEST(ring_evicted_totals_add_up) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  CHECK_EQ(r.evicted_video(), (uint64_t)0);
  add_n(r, 0, 34 * 5 + 1);
  auto a = r.evict();
  add_n(r, 0, 34 * 2);
  auto b = r.evict();
  uint64_t v = 0, au = 0;
  for (auto* g : {&a, &b})
    for (auto& p : *g) v += p.video_total(), au += p.audio_total()[0];
  CHECK(v > 0);
  CHECK_EQ(r.evicted_video(), v);
  CHECK_EQ(r.evicted_audio()[0], au);
}

TEST(cut_takes_whole_buffer_when_short) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  add_n(r, 5000, 20);  // 6 s
  ReplayCut c = plan_cut(r, 30 * kSec, r.evicted_video(), r.evicted_audio());
  CHECK_EQ(c.first_piece, (size_t)0);
  CHECK_EQ(c.start_offset, (uint64_t)5000);
  CHECK_EQ(c.end_offset, 5000 + 20 * kBytes);
  CHECK_EQ(c.skipped_video, (uint64_t)0);
  CHECK(c.skipped_audio.empty() || c.skipped_audio[0] == 0);
}

TEST(cut_last_n_seconds_aligned_to_fragment) {
  ReplayRing r(60000, 25 * kSec, 10 * kSec);
  const int total = 84;  // 25.2 s
  add_n(r, 0, total);
  r.hold(false);
  r.evict();
  uint64_t ev_v = r.evicted_video();
  // 12 s = 40 fragments exactly: the 40th from the end reaches >= 12 s
  ReplayCut c = plan_cut(r, 12 * kSec, ev_v, r.evicted_audio());
  uint64_t start_frag = total - 40;
  CHECK_EQ(c.start_offset, start_frag * kBytes);
  CHECK_EQ(c.end_offset, (uint64_t)total * kBytes);
  CHECK_EQ(c.skipped_video, start_frag * kFrag);
  CHECK_EQ(c.skipped_audio[0], start_frag * kAud);
  // 12.1 s needs one more fragment
  ReplayCut d = plan_cut(r, 12 * kSec + 1, ev_v, r.evicted_audio());
  CHECK_EQ(d.start_offset, (start_frag - 1) * kBytes);
  // first_piece indexes pieces()
  CHECK(c.first_piece < r.pieces().size());
  const ReplayPiece& p = r.pieces()[c.first_piece];
  CHECK(p.start <= c.start_offset && c.start_offset < p.start + p.bytes);
}

TEST(cut_counts_evicted_in_skipped) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  add_n(r, 0, 34 * 6 + 1);
  auto gone = r.evict();
  CHECK(!gone.empty());
  ReplayCut c = plan_cut(r, 5 * kSec, r.evicted_video(), r.evicted_audio());
  uint64_t frags = 34 * 6 + 1;
  uint64_t take = 17;  // 5.1 s
  CHECK_EQ(c.skipped_video, (frags - take) * kFrag);
  CHECK_EQ(c.skipped_audio[0], (frags - take) * kAud);
  CHECK_EQ(c.start_offset, (frags - take) * kBytes);
}

TEST(cut_of_empty_ring_is_empty) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  ReplayCut c = plan_cut(r, 10 * kSec, 0, {});
  CHECK_EQ(c.start_offset, (uint64_t)0);
  CHECK_EQ(c.end_offset, (uint64_t)0);
}

TEST(cut_with_custom_60_minutes) {
  const uint64_t keep = 3600 * kSec;
  ReplayRing r(60000, keep, 10 * kSec);
  const int n = 12000;  // 1 h of 0.3 s fragments
  add_n(r, 0, n);
  CHECK(r.evict().empty());
  ReplayCut c = plan_cut(r, keep, r.evicted_video(), r.evicted_audio());
  CHECK_EQ(c.first_piece, (size_t)0);
  CHECK_EQ(c.start_offset, (uint64_t)0);
  CHECK_EQ(c.skipped_video, (uint64_t)0);
  CHECK_EQ(c.end_offset, (uint64_t)n * kBytes);
}

TEST(ring_offsets_stay_64_bit) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  const uint64_t base = 5ull << 32;
  r.add_fragment(base, 3ull << 30, kFrag, {kAud});
  r.add_fragment(base + (3ull << 30), 3ull << 30, kFrag, {kAud});
  ReplayCut c = plan_cut(r, 100 * kSec, 0, {});
  CHECK_EQ(c.start_offset, base);
  CHECK_EQ(c.end_offset, base + (6ull << 30));
  CHECK_EQ(r.pieces()[0].bytes, 6ull << 30);
}

TEST(ring_evict_oldest_ignores_keep) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  add_n(r, 0, 34 * 2 + 1);  // two full pieces and a live one
  CHECK_EQ(r.pieces().size(), (size_t)3);
  CHECK(r.evict().empty());  // the rest covers less than keep
  r.hold(true);
  CHECK(!r.evict_oldest().has_value());
  r.hold(false);
  auto gone = r.evict_oldest();
  CHECK(gone.has_value());
  if (!gone) return;
  CHECK_EQ(gone->start, (uint64_t)0);
  CHECK_EQ(r.pieces().size(), (size_t)2);
  CHECK_EQ(r.evicted_video(), 34 * kFrag);
  CHECK_EQ(r.evicted_audio()[0], 34 * kAud);
  CHECK(r.evict_oldest().has_value());
  CHECK(!r.evict_oldest().has_value());  // only the live piece is left
  CHECK_EQ(r.pieces().size(), (size_t)1);
  CHECK_EQ(r.pieces()[0].start, 68 * kBytes);
}

TEST(ring_drop_last_fragment) {
  ReplayRing r(60000, 20 * kSec, 10 * kSec);
  add_n(r, 0, 34);  // one full piece
  r.add_fragment(34 * kBytes, kBytes, kFrag, {kAud});  // opens piece 1
  CHECK_EQ(r.pieces().size(), (size_t)2);
  r.drop_last_fragment();  // piece 1 is empty again and goes
  CHECK_EQ(r.pieces().size(), (size_t)1);
  r.drop_last_fragment();
  CHECK_EQ(r.pieces()[0].bytes, 33 * kBytes);
  CHECK_EQ(r.pieces()[0].video_total(), 33 * kFrag);
  CHECK_EQ(r.pieces()[0].frag_offset.size(), (size_t)33);
  CHECK_EQ(r.pieces()[0].frag_offset.back(), 32 * kBytes);
  CHECK(!r.add_fragment(33 * kBytes, kBytes, kFrag, {kAud}));  // the piece is short of 10 s again
  ReplayRing empty(60000, 20 * kSec, 10 * kSec);
  empty.drop_last_fragment();
  CHECK(empty.pieces().empty());
}

TEST(clip_start_never_short) {
  const std::vector<int64_t> idrs = {0, 2000, 4000, 6000, 8000};  // a keyframe every 2 s, video ends at 10 s
  CHECK_EQ(clip_start(idrs, 10000, 6000), (int64_t)4000);         // 4000 is exactly end - target
  CHECK_EQ(clip_start(idrs, 10000, 5000), (int64_t)4000);         // the last one before 5000, so 6 s long
  CHECK_EQ(clip_start(idrs, 10000, 7500), (int64_t)2000);
  CHECK_EQ(clip_start(idrs, 10000, 0), (int64_t)8000);
}

TEST(clip_start_short_cut_takes_first_keyframe) {
  const std::vector<int64_t> idrs = {500, 1500};
  CHECK_EQ(clip_start(idrs, 3000, 2600), (int64_t)500);  // even the first is after end - target
  CHECK_EQ(clip_start(idrs, 3000, INT64_MAX), (int64_t)500);
  CHECK_EQ(clip_start(idrs, 3000, -1), (int64_t)500);
  CHECK_EQ(clip_start({}, 3000, 1000), (int64_t)-1);
}

TEST(ring_two_audio_tracks_skip_separately) {
  ReplayRing r(kTs, 20 * kSec, 10 * kSec);
  for (int i = 0; i < 40; ++i) r.add_fragment(uint64_t(i) * kBytes, kBytes, kFrag, {kAud, i == 0 ? 0 : kAud + 7});
  const ReplayCut c = plan_cut(r, 5 * kSec, r.evicted_video(), r.evicted_audio());
  const uint64_t take = 17;  // 5.1 s
  CHECK_EQ(c.skipped_audio.size(), (size_t)2);
  CHECK(c.skipped_audio[1] != c.skipped_audio[0]);
  CHECK_EQ(c.skipped_audio[0], (40 - take) * kAud);
  CHECK_EQ(c.skipped_audio[1], (39 - take) * (kAud + 7));  // fragment 0 had none
}
TEST(ring_missing_track_counts_zero) {
  ReplayRing r(kTs, 20 * kSec, 10 * kSec);
  r.add_fragment(0, kBytes, kFrag, {kAud});
  r.add_fragment(kBytes, kBytes, kFrag, {kAud, kAud});
  CHECK((r.pieces()[0].audio_total() == std::vector<uint64_t>{2 * kAud, kAud}));
}
