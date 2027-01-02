#include "core/fmp4.h"

namespace javil::fmp4 {
namespace {

constexpr uint32_t fcc(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]);
}

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t rd64(const uint8_t* p) { return uint64_t(rd32(p)) << 32 | rd32(p + 4); }
void wr32(uint8_t* p, uint32_t v) {
  for (int i = 3; i >= 0; --i) *p++ = uint8_t(v >> (8 * i));
}
void wr64(uint8_t* p, uint64_t v) {
  for (int i = 7; i >= 0; --i) *p++ = uint8_t(v >> (8 * i));
}

// Reads the box header at data[pos] and requires the whole box to lie inside data[0..n).
bool read_box(const uint8_t* data, uint64_t n, uint64_t pos, Box& b) {
  if (pos > n || n - pos < 8) return false;
  uint64_t size = rd32(data + pos);
  uint32_t header = 8;
  if (size == 1) {
    if (n - pos < 16) return false;
    size = rd64(data + pos + 8);
    header = 16;
  }
  if (size < header || size > n - pos) return false;  // size 0 (to end of file) is never "complete"
  b = {rd32(data + pos + 4), pos, size, header};
  return true;
}

// Calls fn(box) for each child box inside data[begin..end); stops early on a malformed child or when fn returns false.
// Returns false if a child was malformed or truncated.
template <class F>
bool each_child(const uint8_t* data, uint64_t begin, uint64_t end, F fn) {
  uint64_t pos = begin;
  while (pos < end) {
    Box b;
    if (!read_box(data, end, pos, b)) return false;
    if (!fn(b)) return true;
    pos += b.size;
  }
  return true;
}

struct Tfhd {
  uint32_t track_id = 0, flags = 0, default_duration = 0, default_flags = 0;
  bool has_base = false;
  uint64_t base_offset_pos = 0;  // absolute position of the 8-byte base_data_offset
  uint64_t base = 0;
};

bool parse_tfhd(const uint8_t* d, const Box& b, Tfhd& t) {
  uint64_t p = b.offset + b.header, end = b.offset + b.size;
  if (end - p < 8) return false;
  t.flags = rd32(d + p) & 0xffffff;
  t.track_id = rd32(d + p + 4);
  p += 8;
  auto need = [&](uint64_t k) { return end - p >= k; };
  if (t.flags & 0x1) {
    if (!need(8)) return false;
    t.has_base = true;
    t.base_offset_pos = p;
    t.base = rd64(d + p);
    p += 8;
  }
  if (t.flags & 0x2) {
    if (!need(4)) return false;
    p += 4;
  }
  if (t.flags & 0x8) {
    if (!need(4)) return false;
    t.default_duration = rd32(d + p);
    p += 4;
  }
  if (t.flags & 0x10) {
    if (!need(4)) return false;
    p += 4;
  }
  if (t.flags & 0x20) {
    if (!need(4)) return false;
    t.default_flags = rd32(d + p);
    p += 4;
  }
  return true;
}

bool parse_trun(const uint8_t* d, const Box& b, const Tfhd& th, TrackRun& run) {
  uint64_t p = b.offset + b.header, end = b.offset + b.size;
  if (end - p < 8) return false;
  uint32_t flags = rd32(d + p) & 0xffffff, count = rd32(d + p + 4);
  p += 8;
  if (flags & 0x1) {
    if (end - p < 4) return false;
    if (run.runs == 0) run.data_offset = int32_t(rd32(d + p));
    p += 4;
  }
  ++run.runs;
  uint32_t first_flags = th.default_flags;
  if (flags & 0x4) {
    if (end - p < 4) return false;
    first_flags = rd32(d + p);
    p += 4;
  }
  const uint32_t per = 4 * (((flags & 0x100) != 0) + ((flags & 0x200) != 0) + ((flags & 0x400) != 0) +
                            ((flags & 0x800) != 0));
  if (count > (1u << 20)) return false;  // no real fragment has a million samples; stops a runaway loop when per == 0
  if (per && (end - p) / per < count) return false;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t dur = th.default_duration, size = 0, kind = i == 0 ? first_flags : th.default_flags;
    if (flags & 0x100) { dur = rd32(d + p); p += 4; }
    if (flags & 0x200) { size = rd32(d + p); p += 4; }
    if (flags & 0x400) { kind = rd32(d + p); p += 4; }
    if (flags & 0x800) p += 4;
    run.sample_durations.push_back(dur);
    run.sample_sizes.push_back(size);
    run.sample_flags.push_back(kind);
    run.duration += dur;
  }
  return true;
}

}  // namespace

std::vector<Box> top_level_boxes(const uint8_t* data, size_t n) {
  std::vector<Box> out;
  uint64_t pos = 0;
  Box b;
  while (read_box(data, n, pos, b)) {
    out.push_back(b);
    pos += b.size;
  }
  return out;
}

std::optional<Fragment> parse_moof(const uint8_t* data, size_t n, uint64_t moof_offset) {
  Box moof;
  if (!read_box(data, n, 0, moof) || moof.type != fcc("moof")) return std::nullopt;
  Fragment f{moof_offset, moof.size, 0, {}};
  // the mdat's header may be present while its payload is not: read the size field directly
  if (n - moof.size >= 8) {
    uint64_t sz = rd32(data + moof.size);
    if (sz == 1) sz = n - moof.size >= 16 ? rd64(data + moof.size + 8) : 0;
    f.mdat_size = sz;
  }
  bool bad = false;
  bool walked = each_child(data, moof.header, moof.size, [&](const Box& b) {
    if (b.type != fcc("traf")) return true;
    Tfhd th;
    bool have_tfhd = false;
    TrackRun run{};
    bool inner = each_child(data, b.offset + b.header, b.offset + b.size, [&](const Box& c) {
      if (c.type == fcc("tfhd")) {
        have_tfhd = parse_tfhd(data, c, th);
        run.track_id = th.track_id;
        run.base_data_offset = th.base;
      } else if (c.type == fcc("trun")) {
        if (!have_tfhd || !parse_trun(data, c, th, run)) have_tfhd = false;
      }
      return have_tfhd;
    });
    if (!inner || !have_tfhd) return bad = true, false;
    f.tracks.push_back(std::move(run));
    return true;
  });
  if (!walked || bad) return std::nullopt;
  return f;
}

bool shift_offsets(uint8_t* moof, size_t n, int64_t delta) {
  Box m;
  if (!read_box(moof, n, 0, m) || m.type != fcc("moof")) return false;
  struct Patch { uint64_t at, value; };
  std::vector<Patch> patches;
  bool good = true;
  bool walked = each_child(moof, m.header, m.size, [&](const Box& b) {
    if (b.type != fcc("traf")) return true;
    bool inner = each_child(moof, b.offset + b.header, b.offset + b.size, [&](const Box& c) {
      if (c.type != fcc("tfhd")) return true;
      Tfhd th;
      if (!parse_tfhd(moof, c, th)) return good = false, false;
      if (th.has_base) {
        uint64_t v = th.base;
        if (delta < 0) {
          uint64_t mag = uint64_t(-(delta + 1)) + 1;  // |delta|, safe for INT64_MIN
          if (v < mag) return good = false, false;
          v -= mag;
        } else {
          uint64_t add = uint64_t(delta);
          if (v > UINT64_MAX - add) return good = false, false;
          v += add;
        }
        patches.push_back({th.base_offset_pos, v});
      }
      return true;
    });
    if (!inner) good = false;
    return good;
  });
  if (!walked || !good) return false;
  for (const auto& p : patches) wr64(moof + p.at, p.value);
  return true;
}

bool set_durations(uint8_t* moof, size_t n, uint32_t track_id, const std::vector<uint32_t>& durations) {
  Box m;
  if (!read_box(moof, n, 0, m) || m.type != fcc("moof")) return false;
  std::vector<uint64_t> places;  // of each sample's duration
  bool good = true, found = false;
  const bool walked = each_child(moof, m.header, m.size, [&](const Box& b) {
    if (b.type != fcc("traf")) return true;
    Tfhd th;
    bool have_tfhd = false;
    const bool inner = each_child(moof, b.offset + b.header, b.offset + b.size, [&](const Box& c) {
      if (c.type == fcc("tfhd")) {
        if (!parse_tfhd(moof, c, th)) return good = false, false;
        have_tfhd = true;
        found = found || th.track_id == track_id;
      } else if (c.type == fcc("trun") && th.track_id == track_id) {
        TrackRun run{};
        if (!have_tfhd || !parse_trun(moof, c, th, run)) return good = false, false;
        uint64_t p = c.offset + c.header;
        const uint32_t flags = rd32(moof + p) & 0xffffff;
        if (!(flags & 0x100) && !run.sample_durations.empty()) return good = false, false;
        p += 8 + 4 * (((flags & 0x1) != 0) + ((flags & 0x4) != 0));
        const uint32_t per = 4 * (1 + ((flags & 0x200) != 0) + ((flags & 0x400) != 0) + ((flags & 0x800) != 0));
        for (size_t i = 0; i < run.sample_durations.size(); ++i) places.push_back(p + i * per);
      }
      return true;
    });
    if (!inner) good = false;
    return good;
  });
  if (!walked || !good || !found || places.size() != durations.size()) return false;
  for (size_t i = 0; i < places.size(); ++i) wr32(moof + places[i], durations[i]);
  return true;
}

std::map<uint32_t, uint32_t> track_timescales(const uint8_t* header, size_t n) {
  std::map<uint32_t, uint32_t> out;
  each_child(header, 0, n, [&](const Box& moov) {
    if (moov.type != fcc("moov")) return true;
    each_child(header, moov.offset + moov.header, moov.offset + moov.size, [&](const Box& trak) {
      if (trak.type != fcc("trak")) return true;
      uint32_t id = 0, scale = 0;
      bool have_id = false, have_scale = false;
      auto tb = trak.offset + trak.header, te = trak.offset + trak.size;
      each_child(header, tb, te, [&](const Box& c) {
        if (c.type == fcc("tkhd")) {
          uint64_t p = c.offset + c.header, end = c.offset + c.size;
          if (end - p < 4) return true;
          uint64_t skip = (header[p] == 1) ? 4 + 16 : 4 + 8;  // version/flags, creation and modification times
          if (end - p < skip + 4) return true;
          id = rd32(header + p + skip);
          have_id = true;
        } else if (c.type == fcc("mdia")) {
          each_child(header, c.offset + c.header, c.offset + c.size, [&](const Box& m) {
            if (m.type != fcc("mdhd")) return true;
            uint64_t p = m.offset + m.header, end = m.offset + m.size;
            if (end - p < 4) return false;
            uint64_t skip = (header[p] == 1) ? 4 + 16 : 4 + 8;
            if (end - p < skip + 4) return false;
            scale = rd32(header + p + skip);
            have_scale = true;
            return false;
          });
        }
        return true;
      });
      if (have_id && have_scale) out[id] = scale;
      return true;
    });
    return true;
  });
  return out;
}

std::map<uint32_t, uint32_t> track_handlers(const uint8_t* header, size_t n) {
  std::map<uint32_t, uint32_t> out;
  each_child(header, 0, n, [&](const Box& moov) {
    if (moov.type != fcc("moov")) return true;
    each_child(header, moov.offset + moov.header, moov.offset + moov.size, [&](const Box& trak) {
      if (trak.type != fcc("trak")) return true;
      uint32_t id = 0, handler = 0;
      bool have_id = false, have_handler = false;
      each_child(header, trak.offset + trak.header, trak.offset + trak.size, [&](const Box& c) {
        if (c.type == fcc("tkhd")) {
          uint64_t p = c.offset + c.header, end = c.offset + c.size;
          if (end - p < 4) return true;
          uint64_t skip = (header[p] == 1) ? 4 + 16 : 4 + 8;
          if (end - p < skip + 4) return true;
          id = rd32(header + p + skip);
          have_id = true;
        } else if (c.type == fcc("mdia")) {
          each_child(header, c.offset + c.header, c.offset + c.size, [&](const Box& m) {
            if (m.type != fcc("hdlr")) return true;
            uint64_t p = m.offset + m.header, end = m.offset + m.size;
            if (end - p < 12) return false;  // version/flags, pre_defined, handler_type
            handler = rd32(header + p + 8);
            have_handler = true;
            return false;
          });
        }
        return true;
      });
      if (have_id && have_handler) out[id] = handler;
      return true;
    });
    return true;
  });
  return out;
}

bool sample_has_idr(const uint8_t* s, size_t n) {
  for (size_t i = 0; i + 3 < n; ++i)
    if (s[i] == 0 && s[i + 1] == 0 && s[i + 2] == 1) {
      if ((s[i + 3] & 0x1f) == 5) return true;
      i += 2;
    }
  return false;
}

bool avcc_has_idr(const uint8_t* s, size_t n) {
  for (size_t at = 0; at < n && n - at > 4;) {
    const uint32_t unit = rd32(s + at);
    if (unit == 0 || unit > n - at - 4) return false;
    if ((s[at + 4] & 0x1f) == 5) return true;
    at += 4 + size_t(unit);
  }
  return false;
}

}  // namespace javil::fmp4
