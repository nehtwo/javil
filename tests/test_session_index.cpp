#include <windows.h>
#include <psapi.h>

#include <initializer_list>
#include <utility>
#include <vector>

#include "check.h"
#include "core/fmp4.h"
#include "core/session_index.h"
#include "made_fragments.h"

using namespace javil;
using namespace javil_test;
using V = std::vector<uint32_t>;
using V64 = std::vector<uint64_t>;
using Pairs = std::vector<std::pair<uint32_t, uint32_t>>;

static uint32_t at32(const Bytes& b, size_t p) {
  return p + 4 <= b.size() ? uint32_t(b[p]) << 24 | uint32_t(b[p + 1]) << 16 | uint32_t(b[p + 2]) << 8 | b[p + 3] : 0;
}
static uint64_t at64(const Bytes& b, size_t p) { return uint64_t(at32(b, p)) << 32 | at32(b, p + 4); }
// What is in the nth box of the type along the path, without its header; empty when it is not there.
static Bytes inside(Bytes b, std::initializer_list<std::pair<const char*, int>> path) {
  for (const auto& [name, nth] : path) {
    int left = nth;
    Bytes found;
    for (const fmp4::Box& x : fmp4::top_level_boxes(b.data(), b.size())) {
      const auto* n = reinterpret_cast<const uint8_t*>(name);
      if (x.type != (uint32_t(n[0]) << 24 | uint32_t(n[1]) << 16 | uint32_t(n[2]) << 8 | n[3]) || left-- > 0) continue;
      found.assign(b.begin() + ptrdiff_t(x.offset + x.header), b.begin() + ptrdiff_t(x.offset + x.size));
      break;
    }
    b = std::move(found);
  }
  return b;
}
struct Tables {
  Pairs stts;
  std::vector<std::pair<uint32_t, uint32_t>> stsc;
  V stsz, stss;
  V64 co64;
  uint64_t length = 0;  // mdhd's
  bool has_stss = false;
};
static Tables tables(const Bytes& moov, int track) {
  const auto table = [&](const char* name) {
    return inside(moov, {{"moov", 0}, {"trak", track}, {"mdia", 0}, {"minf", 0}, {"stbl", 0}, {name, 0}});
  };
  Tables t;
  Bytes b = table("stts");
  for (uint32_t i = 0; i < at32(b, 4); ++i) t.stts.push_back({at32(b, 8 + 8 * i), at32(b, 12 + 8 * i)});
  b = table("stsc");
  for (uint32_t i = 0; i < at32(b, 4); ++i) t.stsc.push_back({at32(b, 8 + 12 * i), at32(b, 12 + 12 * i)});
  b = table("stsz");
  for (uint32_t i = 0; i < at32(b, 8); ++i) t.stsz.push_back(at32(b, 12 + 4 * i));
  b = table("stss");
  t.has_stss = !b.empty();
  for (uint32_t i = 0; i < at32(b, 4); ++i) t.stss.push_back(at32(b, 8 + 4 * i));
  b = table("co64");
  for (uint32_t i = 0; i < at32(b, 4); ++i) t.co64.push_back(at64(b, 8 + 8 * i));
  b = inside(moov, {{"moov", 0}, {"trak", track}, {"mdia", 0}, {"mdhd", 0}});
  t.length = at64(b, 24);
  return t;
}
static uint64_t starts_at(const Tables& t, uint32_t sample) {  // 0 is the first
  uint64_t at = 0;
  for (const auto& [count, length] : t.stts)
    for (uint32_t i = 0; i < count; ++i) {
      if (sample-- == 0) return at;
      at += length;
    }
  return at;
}

// The fragment written at `at` in the file; only its first `n` bytes are given.
static bool add_at(SessionIndex& x, Bytes f, uint64_t at, const std::vector<TrackStart>& starts, bool trust = false, size_t n = 0) {
  return fmp4::shift_offsets(f.data(), f.size(), int64_t(at)) && x.add(f.data(), n ? n : f.size(), at, starts, trust);
}
static std::vector<MadeSample> pictures(int count, int key = 0) {  // the key'th is a keyframe; -1: none
  std::vector<MadeSample> v;
  for (int i = 0; i < count; ++i) v.push_back({1000, uint32_t(20 + i), i == key});
  return v;
}
static std::vector<MadeSample> blocks(int count) { return std::vector<MadeSample>(size_t(count), {1024, 9}); }
static uint64_t data_at(const Bytes& f) { return fmp4::top_level_boxes(f.data(), f.size())[0].size + 8; }

TEST(session_index_plain) {
  SessionIndex x;
  const Bytes h = stream_header();
  CHECK(x.begin(h.data(), h.size()));
  const Bytes f = fragment({{1, pictures(30)}, {2, blocks(46)}});
  uint64_t at = h.size(), video = 0, sound = 0;
  V64 places;
  for (int i = 0; i < 3; ++i) {
    CHECK(add_at(x, f, at, {{1, video}, {2, sound}}));
    places.push_back(at + data_at(f));
    at += f.size();
    video += 30000;
    sound += 46 * 1024;
  }
  CHECK_EQ(x.ms(), int64_t(3000));
  CHECK(!x.flags_wrong());
  const Bytes m = x.moov();
  const auto top = fmp4::top_level_boxes(m.data(), m.size());
  CHECK(top.size() == 1 && top[0].size == m.size());
  const Tables v = tables(m, 0), s = tables(m, 1);
  CHECK(v.stts == (Pairs{{90, 1000}}));
  CHECK(v.stss == (V{1, 31, 61}));
  CHECK(v.co64 == places);
  CHECK(v.stsc == (Pairs{{1, 30}}));
  V sizes;
  for (int i = 0; i < 90; ++i) sizes.push_back(uint32_t(20 + i % 30));
  CHECK(v.stsz == sizes);
  CHECK_EQ(v.length, uint64_t(90000));
  CHECK(s.stts == (Pairs{{138, 1024}}));
  CHECK(!s.has_stss);
  CHECK_EQ(s.co64[0], places[0] + 30 * 20 + 29 * 15);
  const Bytes mv = inside(m, {{"moov", 0}, {"mvhd", 0}});
  CHECK_EQ(mv[0], uint8_t(1));
  CHECK_EQ(at32(mv, 20), 1000u);
  CHECK_EQ(int64_t(at64(mv, 24)), x.ms());
  CHECK_EQ(at32(mv, 32), 0x10000u);  // the rest as it was
  const Bytes tk = inside(m, {{"moov", 0}, {"trak", 1}, {"tkhd", 0}});
  CHECK_EQ(at32(tk, 0), 0x01000003u);
  CHECK_EQ(at32(tk, 20), 2u);
  CHECK_EQ(at64(tk, 28), uint64_t(138 * 1024 / 48));
  CHECK_EQ(at32(tk, 36), 0xabcdu);
  CHECK(inside(m, {{"moov", 0}, {"mvex", 0}}).empty());
  CHECK(inside(m, {{"moov", 0}, {"trak", 0}, {"edts", 0}}).empty());
  CHECK_EQ(inside(m, {{"moov", 0}, {"trak", 1}, {"mdia", 0}, {"minf", 0}, {"stbl", 0}, {"stsd", 0}}).size(), size_t(9));
  CHECK_EQ(inside(m, {{"moov", 0}, {"trak", 0}, {"mdia", 0}, {"minf", 0}, {"vmhd", 0}}).size(), size_t(12));
}
TEST(session_index_starts_at_keyframe) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes f = fragment({{1, pictures(10, 4)}});
  CHECK(add_at(x, f, 1000, {{1, 0}}));
  CHECK_EQ(x.ms(), int64_t(200));
  const Tables v = tables(x.moov(), 0);
  CHECK(v.stts == (Pairs{{6, 1000}}));
  CHECK(v.stss == V{1});
  CHECK(v.stsz == (V{24, 25, 26, 27, 28, 29}));
  CHECK(v.co64 == V64{1000 + data_at(f) + 20 + 21 + 22 + 23});
}
TEST(session_index_waits_for_keyframe) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes none = fragment({{1, pictures(10, -1)}, {2, blocks(16)}}), f = fragment({{1, pictures(10)}});
  CHECK(add_at(x, none, 1000, {{1, 0}, {2, 0}}));
  CHECK_EQ(x.ms(), int64_t(0));
  CHECK(tables(x.moov(), 1).stsz.empty());
  CHECK(add_at(x, f, 5000, {{1, 10000}}));
  CHECK_EQ(x.ms(), int64_t(333));
  CHECK(tables(x.moov(), 0).co64 == V64{5000 + data_at(f)});
}
TEST(session_index_first_sound) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes f = fragment({{1, pictures(10)}, {2, blocks(3)}});
  CHECK(add_at(x, f, 1000, {{1, 30000}, {2, 48300}}));
  CHECK(tables(x.moov(), 1).stts == (Pairs{{1, 1324}, {2, 1024}}));
}
TEST(session_index_cut) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes f = fragment({{1, pictures(30)}, {2, blocks(46)}});
  CHECK(add_at(x, f, 1000, {{1, 0}, {2, 0}}));
  x.begin_part();
  // 41 s in: the sound begins 700 units after the picture. In the session the picture is at 1 s, so the sound at 48700.
  CHECK(add_at(x, f, 90000, {{1, 41 * 30000}, {2, 41 * 48000 + 700}}));
  const Tables v = tables(x.moov(), 0), s = tables(x.moov(), 1);
  CHECK(v.stts == (Pairs{{60, 1000}}));
  CHECK(v.stss == (V{1, 31}));
  CHECK_EQ(starts_at(s, 46), uint64_t(48700));
  CHECK_EQ(starts_at(s, 45), uint64_t(45 * 1024));
  CHECK(s.stts == (Pairs{{45, 1024}, {1, 48700 - 45 * 1024}, {46, 1024}}));
}
TEST(session_index_cut_overlap) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes one = fragment({{1, pictures(30)}, {2, blocks(47)}}), two = fragment({{1, pictures(30)}, {2, blocks(46)}});
  CHECK(add_at(x, one, 1000, {{1, 0}, {2, 0}}));  // the sound ends at 48128, the picture at 48000
  x.begin_part();
  CHECK(add_at(x, two, 90000, {{1, 41 * 30000}, {2, 41 * 48000 - 100}}));
  const Tables s = tables(x.moov(), 1);
  CHECK_EQ(s.stsz.size(), size_t(47 + 45));  // the first would start at 47900
  CHECK_EQ(starts_at(s, 47), uint64_t(48000 - 100 + 1024));
  CHECK_EQ(s.co64[1], 90000 + data_at(two) + 30 * 20 + 29 * 15 + 9);
}
TEST(session_index_block_mostly_before_the_cut) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes f = fragment({{1, pictures(30)}, {2, blocks(3)}});
  // The first block starts more than half its length before the picture, the second after it.
  CHECK(add_at(x, f, 1000, {{1, 30000}, {2, 48000 - 600}}));
  CHECK(tables(x.moov(), 1).stts == (Pairs{{1, 1024 + 424}, {1, 1024}}));
}
TEST(session_index_track_without_run) {
  SessionIndex x;
  const Bytes h = stream_header(30000, 2);
  x.begin(h.data(), h.size());
  const Bytes both = fragment({{1, pictures(30)}, {2, blocks(4)}}), none = fragment({{1, pictures(30)}});
  CHECK(add_at(x, both, 1000, {{1, 0}, {2, 0}, {3, 0}}));
  CHECK(add_at(x, none, 9000, {{1, 30000}, {2, 4096}, {3, 0}}));
  CHECK(add_at(x, both, 20000, {{1, 60000}, {2, 4096}, {3, 0}}));
  const Bytes m = x.moov();
  const Tables s = tables(m, 1), e = tables(m, 2);
  CHECK(s.stts == (Pairs{{8, 1024}}));
  CHECK_EQ(s.co64.size(), size_t(2));
  CHECK(e.stts.empty() && e.stsc.empty() && e.stsz.empty() && e.co64.empty());
  CHECK_EQ(e.length, uint64_t(0));
  for (const char* name : {"stts", "stsc", "stsz", "co64"})
    CHECK(!inside(m, {{"moov", 0}, {"trak", 2}, {"mdia", 0}, {"minf", 0}, {"stbl", 0}, {name, 0}}).empty());
}
TEST(session_index_bytes_over_flags) {
  const Bytes h = stream_header();
  auto p = pictures(10);
  p[3].key = true;  // its bytes are not
  p[3].idr = false;
  const Bytes f = fragment({{1, p}});
  SessionIndex x, trusting;
  x.begin(h.data(), h.size());
  CHECK(add_at(x, f, 1000, {{1, 0}}));
  CHECK(tables(x.moov(), 0).stss == V{1});
  CHECK(x.flags_wrong());
  trusting.begin(h.data(), h.size());
  CHECK(add_at(trusting, f, 1000, {{1, 0}}, true));
  CHECK(tables(trusting.moov(), 0).stss == (V{1, 4}));
  CHECK(!trusting.flags_wrong());
}
TEST(session_index_marks) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes f = fragment({{1, pictures(30)}});
  for (int s = 10; s < 20; ++s) CHECK(add_at(x, f, 1000, {{1, uint64_t(s) * 30000}}));
  x.begin_part();
  for (int s = 60; s < 70; ++s) CHECK(add_at(x, f, 1000, {{1, uint64_t(s) * 30000}}));
  CHECK(x.session_ms(15000) == 5000);
  CHECK(x.session_ms(10000) == 0);
  CHECK(!x.session_ms(9999));
  CHECK(!x.session_ms(40000));
  CHECK(!x.session_ms(20000));
  CHECK(x.session_ms(61000) == 11000);
  CHECK(!x.session_ms(70000));
}
TEST(session_index_past_4gb) {
  SessionIndex x;
  const Bytes h = stream_header();
  x.begin(h.data(), h.size());
  const Bytes f = fragment({{1, pictures(30)}});
  CHECK(add_at(x, f, 5'000'000'000, {{1, 0}}));
  CHECK(tables(x.moov(), 0).co64 == V64{5'000'000'000 + data_at(f)});
}
TEST(session_index_refuses) {
  SessionIndex x;
  const Bytes h = stream_header();
  CHECK(!x.begin(h.data(), 24));  // no moov
  CHECK(x.begin(h.data(), h.size()));
  const Bytes f = fragment({{1, pictures(30)}, {2, blocks(4)}});
  CHECK(add_at(x, f, 1000, {{1, 0}, {2, 0}}));
  const Bytes before = x.moov();
  const std::vector<TrackStart> next{{1, 30000}, {2, 4096}};
  CHECK(!add_at(x, f, 9000, next, false, 40));            // in the middle of the moof
  CHECK(!add_at(x, f, 9000, next, false, f.size() - 1));  // and of the mdat
  Bytes past = f;
  past[8 + 16 + 8 + 24 + 20 + 29 * 16 + 4 + 1] = 1;  // the last picture's size, 64 KB more
  CHECK(!add_at(x, past, 9000, next));
  const Bytes other = fragment({{1, pictures(30)}, {9, blocks(4)}});
  CHECK(!add_at(x, other, 9000, {{1, 30000}, {9, 0}}));
  CHECK(!add_at(x, f, 9000, {{1, 30000}}));  // the sound's start is missing
  CHECK(!x.add(f.data(), f.size(), 9000, next));   // it points to another place in the file
  CHECK(x.moov() == before);
  CHECK(add_at(x, f, 9000, next));
}
TEST(session_index_memory) {
  const auto used = [] {
    PROCESS_MEMORY_COUNTERS_EX c{};
    K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof c);
    return c.PrivateUsage;
  };
  const Bytes h = stream_header(60000, 6);
  std::vector<MadeRun> runs{{1, pictures(18)}};
  for (uint32_t t = 2; t <= 7; ++t) runs.push_back({t, blocks(14)});
  const Bytes f = fragment(runs);  // 102 samples
  const size_t before = used();
  SessionIndex x;
  x.begin(h.data(), h.size());
  std::vector<TrackStart> starts;
  for (uint32_t t = 1; t <= 7; ++t) starts.push_back({t, 0});
  for (int i = 0; i < 49020; ++i) {  // 5 million
    if (!add_at(x, f, uint64_t(i) * f.size(), starts)) break;  // ms() below says so
    for (TrackStart& s : starts) s.start += s.track_id == 1 ? 18000 : 14 * 1024;
  }
  const size_t after = used();
  CHECK_EQ(x.ms(), int64_t(49020) * 300);
  CHECK(after < before + 40'000'000);
}
TEST(session_mdat_bytes) {
  CHECK(session_mdat(0x1122334455) ==
        (std::array<uint8_t, 16>{0, 0, 0, 1, 'm', 'd', 'a', 't', 0, 0, 0, 0x11, 0x22, 0x33, 0x44, 0x55}));
}
