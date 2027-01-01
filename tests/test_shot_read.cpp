#include <windows.h>

#include <string>
#include <vector>

#include "check.h"
#include "made_files.h"
#include "made_pictures.h"
#include "shot/shot_read.h"

using namespace javil;
using namespace javil_test;

TEST(read_shot_sizes) {
  Com com;
  Folder f(L"shot_read");
  const std::wstring path = f.dir + L"\\javil-a.png";
  png(path, 400, 200);
  Size size{};
  ClipFrame p;
  CHECK(SUCCEEDED(read_shot(path, {100, 100}, size, p)));
  CHECK(size.w == 400 && size.h == 200 && p.w == 100 && p.h == 50 && p.px.size() == 5000);
  CHECK((p.px[2500] & 0xFFFFFF) == 0x3200C8);
  const uint64_t id = p.id;
  CHECK(SUCCEEDED(read_shot(path, {1000, 1000}, size, p)));  // never made larger
  CHECK(p.w == 400 && p.h == 200 && p.id != id && p.id != 0);
  CHECK(SUCCEEDED(read_shot(path, {}, size, p)) && p.w == 400);
  png(path, 3000, 2);  // a strip keeps a line
  CHECK(SUCCEEDED(read_shot(path, {100, 100}, size, p)) && p.w == 100 && p.h == 1);
}

TEST(read_shot_refuses) {
  Com com;
  Folder f(L"shot_bad");
  const std::wstring path = f.dir + L"\\javil-a.png";
  Size size{};
  ClipFrame p;
  CHECK(FAILED(read_shot(path, {100, 100}, size, p)));  // no such file
  write(path, {});
  CHECK(FAILED(read_shot(path, {100, 100}, size, p)));
  write(path, std::vector<uint8_t>(5000, 7));
  CHECK(FAILED(read_shot(path, {100, 100}, size, p)));
  png(path, 300, 300);
  std::vector<uint8_t> whole = bytes_of(path), half(whole.begin(), whole.begin() + ptrdiff_t(whole.size() / 2));
  write(path, half);  // Windows may show what there is of it
  if (SUCCEEDED(read_shot(path, {100, 100}, size, p))) CHECK(size.w == 300 && p.w == 100 && p.px.size() == 10000);
  write(path, {whole.begin(), whole.begin() + 40});  // nothing after the header
  read_shot(path, {100, 100}, size, p);
  // A header that claims 60000 x 60000, with its checksum.
  const uint8_t ihdr[] = {'I', 'H', 'D', 'R', 0, 0, 0xEA, 0x60, 0, 0, 0xEA, 0x60, 8, 2, 0, 0, 0};
  uint32_t crc = ~0u;
  for (uint8_t b : ihdr) {
    crc ^= b;
    for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
  }
  crc = ~crc;
  std::copy(std::begin(ihdr), std::end(ihdr), whole.begin() + 12);
  for (int i = 0; i < 4; ++i) whole[size_t(29 + i)] = uint8_t(crc >> (24 - 8 * i));
  write(path, whole);
  CHECK(read_shot(path, {100, 100}, size, p) == WINCODEC_ERR_BADIMAGE);
}

TEST(read_shot_shares_the_file) {
  Com com;
  Folder f(L"shot_share");
  const std::wstring path = f.dir + L"\\javil-a.gif";
  write(path, kGif);
  GifFrames g;
  CHECK(SUCCEEDED(g.open(path)));
  CHECK(MoveFileW(path.c_str(), (f.dir + L"\\javil-b.gif").c_str()));
}

TEST(gif_frames_play) {
  Com com;
  Folder f(L"shot_gif");
  const std::wstring path = f.dir + L"\\javil-a.gif";
  write(path, kGif);
  GifFrames g;
  CHECK(SUCCEEDED(g.open(path)));
  CHECK(g.size().w == 2 && g.size().h == 1 && g.count() == 2);
  ClipFrame p;
  int ms = 0;
  const auto shows = [&](uint32_t left, uint32_t right) { return (p.px[0] & 0xFFFFFF) == left && (p.px[1] & 0xFFFFFF) == right; };
  for (int round = 0; round < 2; ++round) {
    CHECK(SUCCEEDED(g.next(p, ms)) && shows(0xFF0000, 0x00FF00) && ms == 500);
    CHECK(SUCCEEDED(g.next(p, ms)) && shows(0xFF0000, 0x0000FF) && ms == 100);
  }
  Size size{};
  CHECK(SUCCEEDED(read_shot(path, {100, 100}, size, p)) && size.w == 2 && p.w == 2 && shows(0xFF0000, 0x00FF00));
}
