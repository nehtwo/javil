#include <cstdint>
#include <vector>

#include "check.h"
#include "core/fmp4.h"
#include "made_fragments.h"

using namespace javil::fmp4;
using namespace javil_test;
TEST(fmp4_top_level_boxes_skips_partial) {
  Bytes d;
  cat(d, put_box("ftyp", Bytes(16, 0)));
  cat(d, put_box("moov", Bytes(8, 0)));
  Bytes moof = two_track_moof();
  d.insert(d.end(), moof.begin(), moof.begin() + moof.size() / 2);
  auto v = top_level_boxes(d.data(), d.size());
  CHECK_EQ(v.size(), size_t(2));
  CHECK_EQ(v[0].offset, uint64_t(0));
  CHECK_EQ(v[0].size, uint64_t(24));
  CHECK_EQ(v[0].type, fcc("ftyp"));
  CHECK_EQ(v[1].offset, uint64_t(24));
  CHECK_EQ(v[1].size, uint64_t(16));
  CHECK_EQ(v[1].type, fcc("moov"));
  CHECK_EQ(v[1].header, 8u);
}
TEST(fmp4_largesize_box) {
  Bytes d;
  be32(d, 1);
  be32(d, fcc("mdat"));
  be64(d, 16 + 5);
  for (int i = 0; i < 5; ++i) d.push_back(0xaa);
  auto v = top_level_boxes(d.data(), d.size());
  CHECK_EQ(v.size(), size_t(1));
  CHECK_EQ(v[0].size, uint64_t(21));
  CHECK_EQ(v[0].header, 16u);
  CHECK_EQ(v[0].type, fcc("mdat"));
  // a 64-bit size larger than the data is a partial box
  d.pop_back();
  CHECK(top_level_boxes(d.data(), d.size()).empty());
}
TEST(fmp4_parse_moof_two_tracks) {
  Bytes moof = two_track_moof();
  Bytes d = moof;
  cat(d, put_box("mdat", Bytes(75, 0)));
  auto f = parse_moof(d.data(), d.size(), 777);
  CHECK(f.has_value());
  if (!f) return;
  CHECK_EQ(f->moof_offset, uint64_t(777));
  CHECK_EQ(f->moof_size, uint64_t(moof.size()));
  CHECK_EQ(f->mdat_size, uint64_t(83));
  CHECK_EQ(f->tracks.size(), size_t(2));
  CHECK_EQ(f->tracks[0].track_id, 1u);
  CHECK_EQ(f->tracks[0].base_data_offset, uint64_t(5000));
  CHECK_EQ(f->tracks[0].duration, uint64_t(3000));
  CHECK(f->tracks[0].sample_sizes == (std::vector<uint32_t>{10, 20, 30}));
  CHECK(f->tracks[0].sample_durations == (std::vector<uint32_t>{1000, 1000, 1000}));
  CHECK_EQ(f->tracks[1].track_id, 2u);
  CHECK_EQ(f->tracks[1].duration, uint64_t(2048));
  // truncated moof and garbage fail cleanly
  CHECK(!parse_moof(d.data(), moof.size() - 3, 0).has_value());
  CHECK(!parse_moof(d.data(), 4, 0).has_value());
}
TEST(fmp4_parse_moof_default_duration) {
  Bytes th;
  be32(th, 0x000009);  // base offset + default sample duration
  be32(th, 1);
  be64(th, 100);
  be32(th, 500);
  Bytes tr;
  be32(tr, 0x000200);  // sizes only
  be32(tr, 2);
  be32(tr, 4);
  be32(tr, 6);
  Bytes tf;
  cat(tf, put_box("tfhd", th));
  cat(tf, put_box("trun", tr));
  Bytes p;
  cat(p, mfhd());
  cat(p, put_box("traf", tf));
  Bytes moof = put_box("moof", p);
  auto f = parse_moof(moof.data(), moof.size(), 0);
  CHECK(f.has_value());
  if (!f) return;
  CHECK_EQ(f->mdat_size, uint64_t(0));
  CHECK_EQ(f->tracks[0].duration, uint64_t(1000));
  CHECK(f->tracks[0].sample_sizes == (std::vector<uint32_t>{4, 6}));
}
TEST(fmp4_parse_moof_rejects_huge_sample_count) {
  Bytes th;
  be32(th, 0x000001);
  be32(th, 1);
  be64(th, 0);
  Bytes tr;
  be32(tr, 0x000000);  // no per-sample fields
  be32(tr, 0xFFFFFFFFu);
  Bytes tf;
  cat(tf, put_box("tfhd", th));
  cat(tf, put_box("trun", tr));
  Bytes p;
  cat(p, mfhd());
  cat(p, put_box("traf", tf));
  Bytes moof = put_box("moof", p);
  CHECK(!parse_moof(moof.data(), moof.size(), 0).has_value());
}
TEST(fmp4_shift_offsets) {
  Bytes d = two_track_moof();
  CHECK(shift_offsets(d.data(), d.size(), -4000));
  auto f = parse_moof(d.data(), d.size(), 0);
  CHECK(f.has_value());
  if (!f) return;
  CHECK_EQ(f->tracks[0].base_data_offset, uint64_t(1000));
  CHECK_EQ(f->tracks[1].base_data_offset, uint64_t(1000));
  CHECK(!shift_offsets(d.data(), d.size() - 5, 1));
}
TEST(fmp4_shift_offsets_above_4gb) {
  Bytes p;
  cat(p, mfhd());
  cat(p, traf(1, 0x100001000ull, {1000}, {10}));
  Bytes d = put_box("moof", p);
  CHECK(shift_offsets(d.data(), d.size(), -0x100000000ll));
  auto f = parse_moof(d.data(), d.size(), 0);
  CHECK(f.has_value());
  if (!f) return;
  CHECK_EQ(f->tracks[0].base_data_offset, uint64_t(0x1000));
  CHECK(shift_offsets(d.data(), d.size(), 0x200000000ll));
  f = parse_moof(d.data(), d.size(), 0);
  CHECK(f.has_value());
  if (!f) return;
  CHECK_EQ(f->tracks[0].base_data_offset, uint64_t(0x200001000ull));
}
TEST(fmp4_shift_offsets_rejects_wrap) {
  Bytes p;
  cat(p, mfhd());
  cat(p, traf(1, 100, {1000}, {10}));
  Bytes d = put_box("moof", p);
  Bytes before = d;
  CHECK(!shift_offsets(d.data(), d.size(), -200));
  CHECK(d == before);
  Bytes q;
  cat(q, mfhd());
  cat(q, traf(1, 0xfffffffffffffff0ull, {1000}, {10}));
  Bytes e = put_box("moof", q);
  Bytes eb = e;
  CHECK(!shift_offsets(e.data(), e.size(), 0x20));
  CHECK(e == eb);
  CHECK(!shift_offsets(d.data(), d.size(), INT64_MIN));
  CHECK(d == before);
}
TEST(fmp4_set_durations) {
  Bytes d = two_track_moof();
  const size_t size = d.size();
  CHECK(set_durations(d.data(), d.size(), 1, {1000, 9000, 1000}));
  CHECK_EQ(d.size(), size);
  auto f = parse_moof(d.data(), d.size(), 0);
  CHECK(f.has_value());
  if (!f) return;
  CHECK(f->tracks[0].sample_durations == (std::vector<uint32_t>{1000, 9000, 1000}));
  CHECK_EQ(f->tracks[0].duration, uint64_t(11000));
  CHECK(f->tracks[0].sample_sizes == (std::vector<uint32_t>{10, 20, 30}));
  CHECK(f->tracks[1].sample_durations == (std::vector<uint32_t>{1024, 1024}));
  CHECK(f->tracks[1].sample_sizes == (std::vector<uint32_t>{7, 8}));
  const Bytes before = d;
  CHECK(!set_durations(d.data(), d.size(), 1, {1000}));  // not one for each
  CHECK(!set_durations(d.data(), d.size(), 9, {}));      // no such track
  CHECK(!set_durations(d.data(), d.size() - 5, 1, {1, 2, 3}));
  CHECK(d == before);
}
TEST(fmp4_timescales) {
  Bytes mv;
  cat(mv, trak(1, false, 60000));
  cat(mv, trak(2, true, 48000));
  Bytes d = put_box("ftyp", Bytes(16, 0));
  cat(d, put_box("moov", mv));
  auto m = track_timescales(d.data(), d.size());
  CHECK_EQ(m.size(), size_t(2));
  CHECK_EQ(m[1], 60000u);
  CHECK_EQ(m[2], 48000u);
  Bytes none = put_box("ftyp", Bytes(16, 0));
  CHECK(track_timescales(none.data(), none.size()).empty());
}
TEST(fmp4_handlers) {
  Bytes mv;
  cat(mv, trak(1, false, 60000, "vide"));
  cat(mv, trak(2, true, 48000, "soun"));
  Bytes d = put_box("ftyp", Bytes(16, 0));
  cat(d, put_box("moov", mv));
  auto m = track_handlers(d.data(), d.size());
  CHECK_EQ(m.size(), size_t(2));
  CHECK_EQ(m[1], fcc("vide"));
  CHECK_EQ(m[2], fcc("soun"));
  CHECK_EQ(track_timescales(d.data(), d.size())[2], 48000u);
  Bytes none = put_box("ftyp", Bytes(16, 0));
  CHECK(track_handlers(none.data(), none.size()).empty());
}
TEST(fmp4_run_places_and_flags) {
  const Bytes d = fragment({{1, {{1000, 9, true}, {1000, 20, false}}}, {2, {{1024, 7, true}}}});
  const auto f = parse_moof(d.data(), d.size(), 0);
  CHECK(f.has_value());
  if (!f) return;
  CHECK_EQ(f->tracks[0].runs, 1);
  CHECK_EQ(f->tracks[0].data_offset, 8);
  CHECK_EQ(f->tracks[0].base_data_offset + 8, f->moof_size + 8);
  CHECK_EQ(f->tracks[1].base_data_offset + 8, f->moof_size + 8 + 29);
  CHECK(f->tracks[0].sample_flags == (std::vector<uint32_t>{kKeyFlags, kOtherFlags}));
}
TEST(fmp4_avcc_idr) {
  CHECK(avcc_has_idr(Bytes{0, 0, 0, 2, 0x65, 1}.data(), 6));
  CHECK(avcc_has_idr(Bytes{0, 0, 0, 1, 0x67, 0, 0, 0, 1, 0x25}.data(), 10));  // after another unit
  CHECK(!avcc_has_idr(Bytes{0, 0, 0, 2, 0x41, 0x65}.data(), 6));
  CHECK(!avcc_has_idr(Bytes{0, 0, 0, 9, 0x65, 1}.data(), 6));  // longer than the sample
  CHECK(!avcc_has_idr(Bytes{0, 0, 0, 0, 0x65}.data(), 5));
  CHECK(!avcc_has_idr(nullptr, 0));
}
TEST(fmp4_idr) {
  const uint8_t a[] = {0, 0, 1, 0x65, 9, 9};
  const uint8_t b[] = {0, 0, 0, 1, 0x67, 1, 2, 0, 0, 1, 0x41, 3};
  const uint8_t c[] = {0, 0, 1, 0x41, 0, 0, 0, 1, 0x65};
  CHECK(sample_has_idr(a, sizeof a));
  CHECK(!sample_has_idr(b, sizeof b));
  CHECK(sample_has_idr(c, sizeof c));
  CHECK(!sample_has_idr(a, 0));
  CHECK(!sample_has_idr(a, 3));
}
