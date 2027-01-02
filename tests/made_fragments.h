#pragma once
// Made-up boxes and fragments, as the fragmented MP4 sink writes them.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "check.h"
#include "core/session_files.h"

namespace javil_test {

using Bytes = std::vector<uint8_t>;

inline constexpr uint32_t fcc(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]);
}
inline void be32(Bytes& b, uint32_t v) {
  for (int i = 3; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i)));
}
inline void be64(Bytes& b, uint64_t v) {
  for (int i = 7; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i)));
}
inline void cat(Bytes& a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); }
inline Bytes put_box(const char (&type)[5], const Bytes& payload) {
  Bytes b;
  be32(b, uint32_t(8 + payload.size()));
  be32(b, fcc(type));
  cat(b, payload);
  return b;
}
inline Bytes mfhd() {
  Bytes p;
  be32(p, 0);
  be32(p, 1);
  return put_box("mfhd", p);
}
inline Bytes tfhd(uint32_t track, uint64_t base) {
  Bytes p;
  be32(p, 0x000001);
  be32(p, track);
  be64(p, base);
  return put_box("tfhd", p);
}
inline Bytes trun(const std::vector<uint32_t>& dur, const std::vector<uint32_t>& size) {
  Bytes p;
  be32(p, 0x000f01);
  be32(p, uint32_t(dur.size()));
  be32(p, 0);  // data offset
  for (size_t i = 0; i < dur.size(); ++i) {
    be32(p, dur[i]);
    be32(p, size[i]);
    be32(p, 0x01010000);  // flags
    be32(p, 0);           // composition offset
  }
  return put_box("trun", p);
}
inline Bytes traf(uint32_t track, uint64_t base, const std::vector<uint32_t>& dur, const std::vector<uint32_t>& size) {
  Bytes p;
  cat(p, tfhd(track, base));
  cat(p, trun(dur, size));
  return put_box("traf", p);
}
inline Bytes two_track_moof() {
  Bytes p;
  cat(p, mfhd());
  cat(p, traf(1, 5000, {1000, 1000, 1000}, {10, 20, 30}));
  cat(p, traf(2, 5000, {1024, 1024}, {7, 8}));
  return put_box("moof", p);
}
inline Bytes mdhd(uint32_t track_dummy, bool v1, uint32_t scale) {
  (void)track_dummy;
  Bytes p;
  be32(p, v1 ? 0x01000000u : 0);
  if (v1) {
    be64(p, 0);
    be64(p, 0);
    be32(p, scale);
    be64(p, 0);
  } else {
    be32(p, 0);
    be32(p, 0);
    be32(p, scale);
    be32(p, 0);
  }
  be32(p, 0);  // language + quality
  return put_box("mdhd", p);
}
inline Bytes hdlr(const char (&type)[5]) {
  Bytes p;
  be32(p, 0);  // version/flags
  be32(p, 0);  // pre_defined
  be32(p, fcc(type));
  for (int i = 0; i < 3; ++i) be32(p, 0);
  p.push_back(0);  // empty name
  return put_box("hdlr", p);
}
inline Bytes trak(uint32_t id, bool v1, uint32_t scale, const char (&handler)[5] = "vide") {
  Bytes th;
  be32(th, 3);
  be32(th, 0);
  be32(th, 0);
  be32(th, id);
  be32(th, 0);
  be32(th, 0);
  Bytes tkhd = put_box("tkhd", th);
  Bytes md = mdhd(id, v1, scale);
  cat(md, hdlr(handler));
  Bytes mdia = put_box("mdia", md);
  Bytes p;
  cat(p, tkhd);
  cat(p, mdia);
  return put_box("trak", p);
}

inline constexpr uint32_t kKeyFlags = 0x02000000, kOtherFlags = 0x01010000;
struct MadeSample {
  uint32_t length, size;
  bool key = true;      // its flags say so
  bool idr = key;       // its bytes do
};
struct MadeRun {
  uint32_t track;
  std::vector<MadeSample> samples;
};
// A moof and its mdat, one run a track, each sample one length-prefixed unit. Samples are at least 5 bytes. Each track's
// base is 8 before its data, in a file that begins with the fragment.
inline Bytes fragment(const std::vector<MadeRun>& runs) {
  uint32_t data = 8 + 16 + 8;  // moof, mfhd and the mdat's header
  for (const MadeRun& r : runs) data += 8 + 24 + 20 + 16 * uint32_t(r.samples.size());
  Bytes moof = mfhd(), mdat;
  for (const MadeRun& r : runs) {
    Bytes t;
    be32(t, 0x000f01);
    be32(t, uint32_t(r.samples.size()));
    be32(t, 8);  // from the track's base
    const uint32_t base = data - 8 + uint32_t(mdat.size());
    for (const MadeSample& s : r.samples) {
      be32(t, s.length);
      be32(t, s.size);
      be32(t, s.key ? kKeyFlags : kOtherFlags);
      be32(t, 0);
      be32(mdat, s.size - 4);
      mdat.push_back(s.idr ? 0x65 : 0x41);
      mdat.resize(mdat.size() + s.size - 5);
    }
    Bytes traf = tfhd(r.track, base);
    cat(traf, put_box("trun", t));
    cat(moof, put_box("traf", traf));
  }
  Bytes out = put_box("moof", moof);
  cat(out, put_box("mdat", mdat));
  return out;
}

// What the sink writes before the first fragment: track 1 is the video, `sounds` more follow. mvhd counts in ms.
inline Bytes stream_header(uint32_t video_scale = 30000, int sounds = 1) {
  Bytes mv;
  for (uint32_t v : {0u, 0u, 0u, 1000u, 0u, 0x10000u}) be32(mv, v);
  Bytes moov = put_box("mvhd", mv);
  for (int i = 0; i <= sounds; ++i) {
    Bytes th;
    for (uint32_t v : {3u, 0u, 0u, uint32_t(i + 1), 0u, 0u, 0xabcdu}) be32(th, v);
    Bytes stbl = put_box("stsd", Bytes{0, 0, 0, 0, 0, 0, 0, 0, uint8_t(i)});
    for (int k = 0; k < 2; ++k) cat(stbl, k ? put_box("stts", Bytes(8)) : put_box("stsz", Bytes(12)));
    Bytes minf = i ? put_box("smhd", Bytes(8)) : put_box("vmhd", Bytes(12));
    cat(minf, put_box("dinf", Bytes(4)));
    cat(minf, put_box("stbl", stbl));
    Bytes mdia = mdhd(0, false, i ? 48000 : video_scale);
    cat(mdia, i ? hdlr("soun") : hdlr("vide"));
    cat(mdia, put_box("minf", minf));
    Bytes trak = put_box("tkhd", th);
    cat(trak, put_box("edts", Bytes(4)));
    cat(trak, put_box("mdia", mdia));
    cat(moov, put_box("trak", trak));
  }
  cat(moov, put_box("mvex", Bytes(8)));
  Bytes out = put_box("ftyp", Bytes(16));
  cat(out, put_box("moov", moov));
  return out;
}

// A made-up finished MP4, with the box that says it is a session.
inline void put_session(const std::wstring& path, bool box = true) {
  Bytes b = put_box("ftyp", Bytes(16));
  cat(b, put_box("mdat", Bytes(100)));
  if (box) cat(b, javil::session_box(61'000, 1));
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  DWORD n = 0;
  WriteFile(h, b.data(), DWORD(b.size()), &n, nullptr);
  CloseHandle(h);
}

}  // namespace javil_test
