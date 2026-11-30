// Host tool: writes javil.ico (Monochrome theme, 16/24/32/48/256, uncompressed 32-bpp DIB entries).
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/pixelart.h"

using namespace javil;

namespace {

void put16(std::vector<uint8_t>& b, uint16_t v) {
  b.push_back(uint8_t(v));
  b.push_back(uint8_t(v >> 8));
}
void put32(std::vector<uint8_t>& b, uint32_t v) {
  put16(b, uint16_t(v));
  put16(b, uint16_t(v >> 16));
}

std::vector<uint8_t> dib_image(int size) {
  auto px = render_icon_pixels(size, ThemeId::Monochrome, false);
  const int mask_stride = ((size + 31) / 32) * 4;
  std::vector<uint8_t> b;
  put32(b, 40);
  put32(b, uint32_t(size));
  put32(b, uint32_t(size) * 2);  // height doubled: XOR bitmap + AND mask
  put16(b, 1);
  put16(b, 32);
  put32(b, 0);  // BI_RGB
  put32(b, uint32_t(size * size * 4 + mask_stride * size));
  put32(b, 0);
  put32(b, 0);
  put32(b, 0);
  put32(b, 0);
  for (int y = size - 1; y >= 0; --y)  // bottom-up
    for (int x = 0; x < size; ++x) put32(b, px[size_t(y) * size + x]);
  b.insert(b.end(), size_t(mask_stride) * size, 0);  // AND mask: alpha does the work
  return b;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: javil_icongen <out.ico>\n");
    return 2;
  }
  const int sizes[] = {16, 24, 32, 48, 256};
  const int n = int(sizeof(sizes) / sizeof(sizes[0]));
  std::vector<std::vector<uint8_t>> images;
  for (int s : sizes) images.push_back(dib_image(s));

  std::vector<uint8_t> out;
  put16(out, 0);  // reserved
  put16(out, 1);  // type: icon
  put16(out, uint16_t(n));
  uint32_t offset = 6 + 16 * uint32_t(n);
  for (int i = 0; i < n; ++i) {
    out.push_back(sizes[i] >= 256 ? 0 : uint8_t(sizes[i]));
    out.push_back(sizes[i] >= 256 ? 0 : uint8_t(sizes[i]));
    out.push_back(0);  // palette colours
    out.push_back(0);
    put16(out, 1);   // planes
    put16(out, 32);  // bpp
    put32(out, uint32_t(images[size_t(i)].size()));
    put32(out, offset);
    offset += uint32_t(images[size_t(i)].size());
  }
  for (auto& img : images) out.insert(out.end(), img.begin(), img.end());

  std::FILE* f = nullptr;
  if (fopen_s(&f, argv[1], "wb") != 0 || !f) {
    std::fprintf(stderr, "cannot open %s\n", argv[1]);
    return 1;
  }
  const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
  std::fclose(f);
  return ok ? 0 : 1;
}
