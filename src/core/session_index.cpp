#include "core/session_index.h"

#include <algorithm>

#include "core/fmp4.h"

namespace javil {
namespace {

constexpr uint32_t fcc(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]);
}
uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

struct Bytes {  // a part of the header
  const uint8_t* p = nullptr;
  size_t n = 0;
};

// Calls on(type, whole box, its header's size) for each box in `in`.
template <class F>
void each(Bytes in, const F& on) {
  for (const fmp4::Box& b : fmp4::top_level_boxes(in.p, in.n)) on(b.type, Bytes{in.p + b.offset, size_t(b.size)}, b.header);
}
Bytes child(Bytes in, uint32_t type) {  // what is in it
  Bytes found;
  each(in, [&](uint32_t t, Bytes b, uint32_t header) {
    if (t == type && !found.p) found = {b.p + header, b.n - header};
  });
  return found;
}

class Writer {
 public:
  std::vector<uint8_t> out;
  void u32(uint32_t v) {
    for (int i = 3; i >= 0; --i) out.push_back(uint8_t(v >> (8 * i)));
  }
  void u64(uint64_t v) {
    u32(uint32_t(v >> 32));
    u32(uint32_t(v));
  }
  void raw(const uint8_t* p, size_t n) { out.insert(out.end(), p, p + n); }
  size_t open(uint32_t type) {
    const size_t at = out.size();
    u32(0);
    u32(type);
    return at;
  }
  size_t open_full(uint32_t type) {
    const size_t at = open(type);
    u32(0);
    return at;
  }
  void close(size_t at) {
    const uint32_t n = uint32_t(out.size() - at);
    for (size_t i = 0; i < 4; ++i) out[at + i] = uint8_t(n >> (24 - 8 * i));
  }
};

// mvhd, tkhd or mdhd as version 1, with this length. They hold: version and flags, two times, `between` bytes, the
// length, the rest.
void timed(Writer& w, uint32_t type, Bytes b, size_t between, uint64_t length) {
  const bool wide = b.n > 0 && b.p[0] == 1;
  const size_t rest = 4 + (wide ? 16 : 8) + between + (wide ? 8 : 4);
  if (b.n < rest) return;
  const size_t at = w.open(type);
  w.u32(0x01000000u | (rd32(b.p) & 0xffffff));
  const uint8_t* p = b.p + 4;
  if (wide) {
    w.raw(p, 16);
    p += 16;
  } else {
    w.u64(rd32(p));
    w.u64(rd32(p + 4));
    p += 8;
  }
  w.raw(p, between);
  w.u64(length);
  w.raw(b.p + rest, b.n - rest);
  w.close(at);
}

uint64_t scaled(uint64_t v, uint64_t to, uint64_t from) {  // v * to / from, for hours in any timescale
  return v / from * to + v % from * to / from;
}
int64_t rounded(int64_t v, int64_t to, int64_t from) {
  const int64_t twice = v / from * to * 2 + v % from * to * 2 / from;
  return twice >= 0 ? (twice + 1) / 2 : -((1 - twice) / 2);
}

}  // namespace

bool SessionIndex::begin(const uint8_t* header, size_t n) {
  *this = {};
  const Bytes moov = child({header, n}, fcc("moov"));
  if (!moov.p) return false;
  const auto scales = fmp4::track_timescales(header, n), kinds = fmp4::track_handlers(header, n);
  int videos = 0;
  each(moov, [&](uint32_t type, Bytes b, uint32_t header_size) {
    if (type != fcc("trak")) return;
    const Bytes tkhd = child({b.p + header_size, b.n - header_size}, fcc("tkhd"));
    const size_t id_at = tkhd.n && tkhd.p[0] == 1 ? 20 : 12;
    Track t;
    if (tkhd.n >= id_at + 4) t.id = rd32(tkhd.p + id_at);
    if (const auto s = scales.find(t.id); s != scales.end() && s->second) t.timescale = s->second;
    if (const auto k = kinds.find(t.id); k != kinds.end()) t.video = k->second == fcc("vide");
    videos += t.video;
    tracks_.push_back(std::move(t));
  });
  if (videos != 1) {
    *this = {};
    return false;
  }
  moov_.assign(moov.p, moov.p + moov.n);
  return true;
}

void SessionIndex::begin_part() {
  waiting_ = true;
  for (Track& t : tracks_) t.started = false;
}

SessionIndex::Track* SessionIndex::track(uint32_t id) {
  for (Track& t : tracks_)
    if (t.id == id) return &t;
  return nullptr;
}

const SessionIndex::Track& SessionIndex::video() const {
  static const Track none;
  for (const Track& t : tracks_)
    if (t.video) return t;
  return none;
}

void SessionIndex::add_length(Track& t, uint32_t units) {
  if (!t.lengths.empty() && t.lengths.back().value == units)
    ++t.lengths.back().count;
  else
    t.lengths.push_back({1, units});
  t.length += units;
}

void SessionIndex::lengthen_last(Track& t, uint32_t units) {
  if (units == 0 || t.lengths.empty()) return;
  const uint32_t was = t.lengths.back().value;
  if (--t.lengths.back().count == 0) t.lengths.pop_back();
  t.length -= was;
  add_length(t, was + units);
}

bool SessionIndex::add(const uint8_t* fragment, size_t n, uint64_t at, const std::vector<TrackStart>& starts,
                       bool trust_flags) {
  // Everything is checked before anything is changed.
  const auto f = fmp4::parse_moof(fragment, n, 0);
  if (!f || f->mdat_size < 8 || (!trust_flags && f->mdat_size > n - f->moof_size)) return false;
  const uint64_t end = f->moof_size + f->mdat_size;
  struct Piece {
    Track* track;
    const fmp4::TrackRun* run;
    uint64_t start;
  };
  // Where a track's first sample is in the fragment; 0, which is never right, when that is not in here.
  const auto data_of = [&](const fmp4::TrackRun& run) -> uint64_t {
    const uint64_t from = run.base_data_offset - at + uint64_t(int64_t(run.data_offset));
    return run.base_data_offset >= at && from <= end ? from : 0;
  };
  std::vector<Piece> pieces;
  const fmp4::TrackRun* pictures = nullptr;
  uint64_t pictures_start = 0;
  for (const fmp4::TrackRun& run : f->tracks) {
    if (run.sample_sizes.empty()) continue;
    Track* t = track(run.track_id);
    const auto s = std::find_if(starts.begin(), starts.end(), [&](const TrackStart& x) { return x.track_id == run.track_id; });
    if (!t || s == starts.end() || run.runs != 1) return false;
    uint64_t data = data_of(run);
    if (data < f->moof_size + 8) return false;
    for (uint32_t size : run.sample_sizes) data += size;
    if (data > end) return false;
    for (const Piece& p : pieces)
      if (p.track == t) return false;
    pieces.push_back({t, &run, s->start});
    if (t->video) {
      pictures = &run;
      pictures_start = s->start;
    }
  }

  std::vector<uint32_t> keys;  // of the pictures in here
  if (pictures) {
    uint64_t data = data_of(*pictures);
    for (size_t i = 0; i < pictures->sample_sizes.size(); ++i) {
      const bool flag = !(pictures->sample_flags[i] & 0x10000);
      const bool key = trust_flags ? flag : fmp4::avcc_has_idr(fragment + data, pictures->sample_sizes[i]);
      if (key != flag) flags_wrong_ = true;
      if (key) keys.push_back(uint32_t(i));
      data += pictures->sample_sizes[i];
    }
  }
  size_t first_picture = 0;
  if (waiting_) {
    if (keys.empty()) return true;
    first_picture = keys.front();
    uint64_t t = pictures_start;
    for (size_t i = 0; i < first_picture; ++i) t += pictures->sample_durations[i];
    parts_.push_back({int64_t(t), int64_t(video().length)});
    waiting_ = false;
  }

  const int64_t part_stream = parts_.back().stream, part_session = parts_.back().session;
  const int64_t video_scale = video().timescale;
  for (const Piece& p : pieces) {
    Track& t = *p.track;
    const fmp4::TrackRun& run = *p.run;
    uint64_t data = data_of(run);
    int64_t start = int64_t(p.start);
    uint32_t taken = 0;
    for (size_t i = 0; i < run.sample_sizes.size(); ++i) {
      uint32_t length = run.sample_durations[i];
      bool take = true;
      if (t.video) {
        take = i >= first_picture;
      } else if (!t.started) {
        // Sound counts from the block that starts half its length before the part's first picture, or later. It goes where
        // it belongs: the block before is made longer, or this one when it is the first of all.
        const int64_t wanted = rounded(part_session - part_stream, t.timescale, video_scale) + start;
        const int64_t first = rounded(part_session, t.timescale, video_scale) - int64_t(length) / 2;
        const int64_t gap = wanted - int64_t(t.length);
        take = wanted >= first && (t.sizes.empty() || gap >= -1);  // 1 off is the rounding; more would overlap
        if (take) {
          if (t.sizes.empty())
            length = uint32_t(std::clamp<int64_t>(gap + length, 1, UINT32_MAX));
          else
            lengthen_last(t, uint32_t(std::clamp<int64_t>(gap, 0, INT32_MAX)));
          t.started = true;
        }
      }
      if (take) {
        if (taken++ == 0) t.chunks.push_back(at + data);
        t.sizes.push_back(run.sample_sizes[i]);
        add_length(t, length);
        if (t.video && std::binary_search(keys.begin(), keys.end(), uint32_t(i))) t.keys.push_back(uint32_t(t.sizes.size()));
      }
      data += run.sample_sizes[i];
      start += run.sample_durations[i];
    }
    if (taken && (t.chunks_of.empty() || t.chunks_of.back().value != taken))
      t.chunks_of.push_back({uint32_t(t.chunks.size()), taken});
  }
  return true;
}

int64_t SessionIndex::ms() const { return int64_t(scaled(video().length, 1000, video().timescale)); }

std::optional<int64_t> SessionIndex::session_ms(int64_t stream_ms) const {
  const Track& v = video();
  const int64_t at = rounded(stream_ms, v.timescale, 1000);
  for (size_t i = 0; i < parts_.size(); ++i) {
    const int64_t end = i + 1 < parts_.size() ? parts_[i + 1].session : int64_t(v.length);
    const int64_t in = at - parts_[i].stream;
    if (in >= 0 && in < end - parts_[i].session) return rounded(parts_[i].session + in, 1000, v.timescale);
  }
  return std::nullopt;
}

std::vector<uint8_t> SessionIndex::moov() const {
  const Bytes header{moov_.data(), moov_.size()};
  const Bytes mvhd = child(header, fcc("mvhd"));
  const size_t scale_at = mvhd.n && mvhd.p[0] == 1 ? 20 : 12;
  const uint32_t scale = mvhd.n >= scale_at + 4 ? std::max(rd32(mvhd.p + scale_at), 1u) : 1000;
  uint64_t longest = 0;
  for (const Track& t : tracks_) longest = std::max(longest, scaled(t.length, scale, t.timescale));

  Writer w;
  size_t samples = 0, chunks = 0;
  for (const Track& t : tracks_) samples += t.sizes.size(), chunks += t.chunks.size();
  w.out.reserve(moov_.size() + samples * 4 + chunks * 16 + 65536);
  const size_t moov = w.open(fcc("moov"));
  size_t next = 0;
  const auto tables = [&](const Track& t, Bytes stbl) {
    const size_t box = w.open(fcc("stbl"));
    each(stbl, [&](uint32_t type, Bytes b, uint32_t) {
      if (type == fcc("stsd")) w.raw(b.p, b.n);
    });
    size_t at = w.open_full(fcc("stts"));
    w.u32(uint32_t(t.lengths.size()));
    for (const Run& r : t.lengths) w.u32(r.count), w.u32(r.value);
    w.close(at);
    if (t.video) {
      at = w.open_full(fcc("stss"));
      w.u32(uint32_t(t.keys.size()));
      for (uint32_t k : t.keys) w.u32(k);
      w.close(at);
    }
    at = w.open_full(fcc("stsc"));
    w.u32(uint32_t(t.chunks_of.size()));
    for (const Run& r : t.chunks_of) w.u32(r.count), w.u32(r.value), w.u32(1);
    w.close(at);
    at = w.open_full(fcc("stsz"));
    w.u32(0);
    w.u32(uint32_t(t.sizes.size()));
    for (uint32_t s : t.sizes) w.u32(s);
    w.close(at);
    at = w.open_full(fcc("co64"));
    w.u32(uint32_t(t.chunks.size()));
    for (uint64_t c : t.chunks) w.u64(c);
    w.close(at);
    w.close(box);
  };
  // Every box of a track as it was, but for the tables and the lengths.
  const auto copy = [&](const auto& self, const Track& t, Bytes in) -> void {
    each(in, [&](uint32_t type, Bytes b, uint32_t header_size) {
      const Bytes inside{b.p + header_size, b.n - header_size};
      if (type == fcc("stbl")) return tables(t, inside);
      if (type == fcc("tkhd")) return timed(w, type, inside, 8, scaled(t.length, scale, t.timescale));
      if (type == fcc("mdhd")) return timed(w, type, inside, 4, t.length);
      if (type == fcc("edts")) return;
      if (type != fcc("mdia") && type != fcc("minf")) return w.raw(b.p, b.n);
      const size_t at = w.open(type);
      self(self, t, inside);
      w.close(at);
    });
  };
  each(header, [&](uint32_t type, Bytes b, uint32_t header_size) {
    const Bytes inside{b.p + header_size, b.n - header_size};
    if (type == fcc("mvhd")) return timed(w, type, inside, 4, longest);
    if (type == fcc("mvex")) return;
    if (type != fcc("trak")) return w.raw(b.p, b.n);
    const size_t at = w.open(type);
    copy(copy, tracks_[next++], inside);
    w.close(at);
  });
  w.close(moov);
  return std::move(w.out);
}

std::array<uint8_t, 16> session_mdat(uint64_t size) {
  std::array<uint8_t, 16> b{0, 0, 0, 1, 'm', 'd', 'a', 't'};
  for (size_t i = 0; i < 8; ++i) b[8 + i] = uint8_t(size >> (56 - 8 * i));
  return b;
}

}  // namespace javil
