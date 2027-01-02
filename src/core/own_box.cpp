#include "core/own_box.h"

#include <windows.h>

#include <cstring>

namespace javil {
namespace {

constexpr uint32_t kUuid = 0x75756964;

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

struct View {
  HANDLE h;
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
struct File : View {
  File(const std::wstring& path, DWORD access)
      : View{CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)} {}
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  ~File() {
    if (ok()) CloseHandle(h);
  }
  bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

// Steps over the top-level boxes by their headers and calls on_box(offset, size, type) for each. True when they end
// exactly at the end of the file, which has at least one.
template <class OnBox>
bool walk_boxes(const View& f, uint64_t length, const OnBox& on_box) {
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

uint64_t length_of(const View& f) {
  LARGE_INTEGER n{};
  return GetFileSizeEx(f.h, &n) ? uint64_t(n.QuadPart) : 0;
}

}  // namespace

std::vector<uint8_t> begin_own_box(const BoxId& id) {
  std::vector<uint8_t> b{0, 0, 0, 0, 'u', 'u', 'i', 'd'};
  b.insert(b.end(), id.begin(), id.end());
  return b;
}

void end_own_box(std::vector<uint8_t>& b) {
  for (int i = 0; i < 4; ++i) b[size_t(i)] = uint8_t(b.size() >> (24 - 8 * i));
}

bool is_own_box(const uint8_t* box, size_t n, const BoxId& id) {
  return box && n >= kOwnBoxHead && rd32(box) == n && rd32(box + 4) == kUuid && std::memcmp(box + 8, id.data(), id.size()) == 0;
}

bool append_own_box(const std::wstring& path, const std::vector<uint8_t>& box) {
  const File f(path, GENERIC_READ | GENERIC_WRITE);
  return f.ok() && append_own_box(f.h, box);
}

bool append_own_box(void* file, const std::vector<uint8_t>& box) {
  const View f{file};
  const uint64_t length = length_of(f);
  if (!walk_boxes(f, length, [](uint64_t, uint64_t, uint32_t) {}) || !f.seek(length)) return false;
  DWORD done = 0;
  if (WriteFile(f.h, box.data(), DWORD(box.size()), &done, nullptr) && done == box.size()) return true;
  if (f.seek(length)) SetEndOfFile(f.h);  // back to the clip as it was
  return false;
}

bool read_own_boxes(const std::wstring& path, uint64_t most, const std::function<void(const std::vector<uint8_t>&)>& on_box) {
  const File f(path, GENERIC_READ);
  return f.ok() && read_own_boxes(f.h, most, on_box);
}

bool read_own_boxes(void* file, uint64_t most, const std::function<void(const std::vector<uint8_t>&)>& on_box) {
  const View f{file};
  return walk_boxes(f, length_of(f), [&](uint64_t at, uint64_t size, uint32_t type) {
    if (type != kUuid || size > most) return;
    std::vector<uint8_t> b(static_cast<size_t>(size));
    if (f.read(at, b.data(), b.size())) on_box(b);
  });
}

}  // namespace javil
