#include "core/track_names.h"

#include <windows.h>

#include <cstring>

namespace javil {
namespace {

constexpr uint32_t kUuid = 0x75756964;
constexpr uint8_t kId[16] = {0x6a, 0x61, 0x76, 0x69, 0x6c, 0x2d, 0x74, 0x72,
                             0x61, 0x63, 0x6b, 0x73, 0x2d, 0x76, 0x30, 0x31};  // "javil-tracks-v01"
constexpr uint8_t kVersion = 1;
constexpr size_t kIdAt = 8, kVersionAt = 24, kCountAt = 25, kNamesAt = 26;
constexpr size_t kMaxNames = 255, kMaxNameBytes = 255;
constexpr uint64_t kMaxBox = kNamesAt + kMaxNames * (1 + kMaxNameBytes);

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

std::string utf8(const std::wstring& w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n > 0 ? n : 0), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  if (s.size() > kMaxNameBytes) {
    size_t cut = kMaxNameBytes;
    while (cut > 0 && (uint8_t(s[cut]) & 0xC0) == 0x80) --cut;  // not inside a character
    s.resize(cut);
  }
  return s;
}

struct File {
  HANDLE h;
  File(const std::wstring& path, DWORD access)
      : h(CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  ~File() {
    if (ok()) CloseHandle(h);
  }
  bool ok() const { return h != INVALID_HANDLE_VALUE; }
  bool seek(uint64_t at) const {
    LARGE_INTEGER pos;
    pos.QuadPart = LONGLONG(at);
    return SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) != FALSE;
  }
  bool read(uint64_t at, uint8_t* p, size_t n) const {
    DWORD got = 0;
    return seek(at) && ReadFile(h, p, DWORD(n), &got, nullptr) && got == n;
  }
};

// Steps over the top-level boxes by their headers and calls on_box(offset, size, type) for each. True when they end
// exactly at the end of the file, which has at least one.
template <class OnBox>
bool walk_boxes(const File& f, uint64_t length, const OnBox& on_box) {
  uint64_t at = 0;
  while (at < length) {
    uint8_t head[16];
    if (length - at < 8 || !f.read(at, head, 8)) return false;
    uint64_t size = rd32(head), header = 8;
    if (size == 1) {
      header = 16;
      if (length - at < 16 || !f.read(at + 8, head + 8, 8)) return false;
      size = uint64_t(rd32(head + 8)) << 32 | rd32(head + 12);
    }
    if (size < header || size > length - at) return false;  // 0 as well: a box that runs to the end of the file
    on_box(at, size, rd32(head + 4));
    at += size;
  }
  return length > 0;
}

uint64_t length_of(const File& f) {
  LARGE_INTEGER n{};
  return GetFileSizeEx(f.h, &n) ? uint64_t(n.QuadPart) : 0;
}

}  // namespace

std::vector<uint8_t> track_names_box(const std::vector<std::wstring>& names) {
  if (names.empty() || names.size() > kMaxNames) return {};
  std::vector<uint8_t> b{0, 0, 0, 0, 'u', 'u', 'i', 'd'};
  b.insert(b.end(), std::begin(kId), std::end(kId));
  b.push_back(kVersion);
  b.push_back(uint8_t(names.size()));
  for (const std::wstring& name : names) {
    const std::string s = utf8(name);
    b.push_back(uint8_t(s.size()));
    b.insert(b.end(), s.begin(), s.end());
  }
  for (int i = 0; i < 4; ++i) b[size_t(i)] = uint8_t(b.size() >> (24 - 8 * i));
  return b;
}

std::vector<std::wstring> parse_track_names(const uint8_t* box, size_t n) {
  if (!box || n < kNamesAt || rd32(box) != n || rd32(box + 4) != kUuid ||
      std::memcmp(box + kIdAt, kId, sizeof kId) != 0 || box[kVersionAt] != kVersion)
    return {};
  std::vector<std::wstring> names;
  size_t at = kNamesAt;
  for (size_t i = 0; i < box[kCountAt]; ++i) {
    if (at >= n || box[at] > n - at - 1) return {};
    const int len = box[at];
    const char* s = reinterpret_cast<const char*>(box + at + 1);
    std::wstring name;
    if (len > 0) {
      const int w = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, len, nullptr, 0);
      if (w <= 0) return {};
      name.resize(size_t(w));
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, len, name.data(), w);
    }
    names.push_back(std::move(name));
    at += 1 + size_t(len);
  }
  return at == n ? names : std::vector<std::wstring>{};
}

bool append_track_names(const std::wstring& path, const std::vector<std::wstring>& names) {
  const std::vector<uint8_t> box = track_names_box(names);
  if (box.empty()) return false;
  const File f(path, GENERIC_READ | GENERIC_WRITE);
  if (!f.ok()) return false;
  const uint64_t length = length_of(f);
  if (!walk_boxes(f, length, [](uint64_t, uint64_t, uint32_t) {}) || !f.seek(length)) return false;
  DWORD done = 0;
  if (WriteFile(f.h, box.data(), DWORD(box.size()), &done, nullptr) && done == box.size()) return true;
  if (f.seek(length)) SetEndOfFile(f.h);  // back to the clip as it was
  return false;
}

std::vector<std::wstring> read_track_names(const std::wstring& path) {
  std::vector<std::wstring> names;
  const File f(path, GENERIC_READ);
  if (!f.ok()) return names;
  const bool whole = walk_boxes(f, length_of(f), [&](uint64_t at, uint64_t size, uint32_t type) {
    if (type != kUuid || size > kMaxBox) return;
    std::vector<uint8_t> b(static_cast<size_t>(size));
    if (!f.read(at, b.data(), b.size())) return;
    if (std::vector<std::wstring> found = parse_track_names(b.data(), b.size()); !found.empty()) names = found;
  });
  return whole ? names : std::vector<std::wstring>{};
}

}  // namespace javil
