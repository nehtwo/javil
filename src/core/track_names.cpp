#include "core/track_names.h"

#include <windows.h>

#include "core/own_box.h"

namespace javil {
namespace {

constexpr BoxId kId = {0x6a, 0x61, 0x76, 0x69, 0x6c, 0x2d, 0x74, 0x72,
                       0x61, 0x63, 0x6b, 0x73, 0x2d, 0x76, 0x30, 0x31};  // "javil-tracks-v01"
constexpr uint8_t kVersion = 1;
constexpr size_t kVersionAt = kOwnBoxHead, kCountAt = 25, kNamesAt = 26;
constexpr size_t kMaxNames = 255, kMaxNameBytes = 255;
constexpr uint64_t kMaxBox = kNamesAt + kMaxNames * (1 + kMaxNameBytes);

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

}  // namespace

std::vector<uint8_t> track_names_box(const std::vector<std::wstring>& names) {
  if (names.empty() || names.size() > kMaxNames) return {};
  std::vector<uint8_t> b = begin_own_box(kId);
  b.push_back(kVersion);
  b.push_back(uint8_t(names.size()));
  for (const std::wstring& name : names) {
    const std::string s = utf8(name);
    b.push_back(uint8_t(s.size()));
    b.insert(b.end(), s.begin(), s.end());
  }
  end_own_box(b);
  return b;
}

std::vector<std::wstring> parse_track_names(const uint8_t* box, size_t n) {
  if (!is_own_box(box, n, kId) || n < kNamesAt || box[kVersionAt] != kVersion) return {};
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
  return !box.empty() && append_own_box(path, box);
}

std::vector<std::wstring> read_track_names(const std::wstring& path) {
  std::vector<std::wstring> names;
  const bool whole = read_own_boxes(path, kMaxBox, [&](const std::vector<uint8_t>& b) {
    if (std::vector<std::wstring> found = parse_track_names(b.data(), b.size()); !found.empty()) names = found;
  });
  return whole ? names : std::vector<std::wstring>{};
}

}  // namespace javil
