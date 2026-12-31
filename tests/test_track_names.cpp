#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include "check.h"
#include "core/audio_mix.h"
#include "core/settings.h"
#include "core/track_names.h"

using namespace javil;
using Bytes = std::vector<uint8_t>;
using Names = std::vector<std::wstring>;

static const Names kSix{L"Mix", L"Mic", L"Game", L"Discord", L"Caf\u00e9", L"Other"};

static Bytes read_all(const std::wstring& path) {
  Bytes b;
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return b;
  b.resize(GetFileSize(h, nullptr));
  DWORD got = 0;
  if (!b.empty()) ReadFile(h, b.data(), DWORD(b.size()), &got, nullptr);
  CloseHandle(h);
  return b;
}
static void write_all(const std::wstring& path, const Bytes& b) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  DWORD done = 0;
  CHECK(h != INVALID_HANDLE_VALUE && WriteFile(h, b.data(), DWORD(b.size()), &done, nullptr));
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}
// A closed `ftyp`, then an `mdat` with a 64-bit size: 12 + 20 bytes.
static Bytes small_mp4() {
  return {0, 0, 0, 12, 'f', 't', 'y', 'p', 'm', 'p', '4', '2',
          0, 0, 0, 1,  'm', 'd', 'a', 't', 0,   0,   0,   0, 0, 0, 0, 20, 9, 8, 7, 6};
}

TEST(track_names_box_bytes) {
  const Bytes want{0,    0,    0,    30,   'u',  'u',  'i',  'd',  0x6a, 0x61, 0x76, 0x69, 0x6c, 0x2d, 0x74,
                   0x72, 0x61, 0x63, 0x6b, 0x73, 0x2d, 0x76, 0x30, 0x31, 1,    1,    3,    'M',  'i',  'x'};
  CHECK(track_names_box({L"Mix"}) == want);
  CHECK(track_names_box({}).empty());
  CHECK(track_names_box(Names(256, L"a")).empty());
}

TEST(track_names_round_trip) {
  const Bytes b = track_names_box(kSix);
  CHECK(parse_track_names(b.data(), b.size()) == kSix);
}

TEST(track_names_cuts_a_long_name_at_a_character) {
  // 254 one-byte characters, then one of two bytes that would end at 256.
  const Bytes b = track_names_box({std::wstring(254, L'a') + L"\u00e9", L"Mic"});
  CHECK(parse_track_names(b.data(), b.size()) == (Names{std::wstring(254, L'a'), L"Mic"}));
}

TEST(track_names_rejects) {
  const Bytes good = track_names_box(kSix);
  CHECK_EQ(good.size(), size_t(26 + 6 + 3 + 3 + 4 + 7 + 5 + 5));
  if (good.size() < 27) return;
  const auto rejected = [](const Bytes& b) { return parse_track_names(b.data(), b.size()).empty(); };
  Bytes b = good;
  b[8] ^= 1;  // another program's id
  CHECK(rejected(b));
  b = good;
  b[24] = 2;  // a later version
  CHECK(rejected(b));
  b = good;
  b[26] = 200;  // a length past the end
  CHECK(rejected(b));
  b = good;
  b[25] = 7;  // more names than there are
  CHECK(rejected(b));
  b = good;
  b.pop_back();
  CHECK(rejected(b));
  b = good;
  b[27] = 0xFF;  // not UTF-8
  CHECK(rejected(b));
  CHECK(parse_track_names(nullptr, 0).empty());
}

TEST(track_names_append_file) {
  const std::wstring path = javil_test::tmp_path(L"names.mp4");
  const Bytes before = small_mp4();
  write_all(path, before);
  CHECK(read_track_names(path).empty());
  CHECK(append_track_names(path, kSix));
  CHECK(read_track_names(path) == kSix);
  const Bytes after = read_all(path);
  CHECK_EQ(after.size(), before.size() + track_names_box(kSix).size());
  CHECK(after.size() > before.size() && std::equal(before.begin(), before.end(), after.begin()));
  DeleteFileW(path.c_str());
}

TEST(track_names_refuses_open_file) {
  const std::wstring path = javil_test::tmp_path(L"names-open.mp4");
  Bytes to_the_end = small_mp4(), short_file = small_mp4(), no_header = small_mp4();
  to_the_end[15] = 0;  // size 0: the box runs to the end of the file, so anything added would be inside it
  short_file.pop_back();
  no_header.insert(no_header.end(), {0, 0, 0});
  for (const Bytes& b : {to_the_end, short_file, no_header, Bytes{}}) {
    write_all(path, b);
    CHECK(!append_track_names(path, kSix));
    CHECK(read_all(path) == b);
    CHECK(read_track_names(path).empty());
  }
  write_all(path, small_mp4());
  CHECK(!append_track_names(path, {}));
  CHECK(read_all(path) == small_mp4());
  DeleteFileW(path.c_str());
  CHECK(!append_track_names(path, kSix));  // no file: none is made
  CHECK(GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES);
}

TEST(sound_track_names_layout) {
  const Names apps{kRecordedWindowApp, L"discord.exe"};
  const std::vector<int> stems = stem_slots(true, true, false, true, apps.size(), false);
  CHECK(sound_track_names(stems, apps, 4) == (Names{L"Mix", L"Mic", L"Recorded window", L"discord.exe"}));
  CHECK(sound_track_names(stems, apps, 1) == Names{L"Mix"});  // the encoder took the mix alone
  CHECK(sound_track_names(stems, apps, 0).empty());           // no sound
  CHECK(sound_track_names(stems, apps, 3).empty());           // never a wrong name
  CHECK(sound_track_names(stem_slots(true, true, true, false, 0, false), {}, 3) == (Names{L"Mix", L"Mic", L"System"}));
  CHECK(sound_track_names(stem_slots(true, true, true, false, 0, true), {}, 6) ==
        (Names{L"Mix", L"Mic", L"Game", L"Discord", L"Browser", L"Other"}));
  CHECK(sound_track_names(stem_slots(true, false, true, false, 0, true), {}, 5) ==
        (Names{L"Mix", L"Game", L"Discord", L"Browser", L"Other"}));
}
