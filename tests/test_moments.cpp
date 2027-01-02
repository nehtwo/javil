#include <windows.h>

#include <string>
#include <vector>

#include "check.h"
#include "core/moments.h"
#include "core/track_names.h"

using namespace javil;
using Bytes = std::vector<uint8_t>;
using Moments = std::vector<int64_t>;

static const Moments kThree{0, 61'250, 3'600'000};

static void write_all(const std::wstring& path, const Bytes& b) {
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  DWORD done = 0;
  CHECK(h != INVALID_HANDLE_VALUE && WriteFile(h, b.data(), DWORD(b.size()), &done, nullptr));
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}
static Bytes small_mp4() { return {0, 0, 0, 12, 'f', 't', 'y', 'p', 'm', 'p', '4', '2'}; }

TEST(moments_box_bytes) {
  const Bytes want{0,   0,   0,   31,  'u', 'u', 'i', 'd', 'j', 'a', 'v', 'i', 'l', '-', 'm', 'o',
                   'm', 'e', 'n', 't', 's', '-', '0', '1', 1,   0,   1,   0,   0,   1,   2};
  CHECK(moments_box({258}) == want);
  CHECK(moments_box({}).empty());
}

TEST(moments_round_trip_and_reject) {
  const Bytes good = moments_box(kThree);
  CHECK(parse_moments(good.data(), good.size()) == kThree);
  const auto rejected = [](const Bytes& b) { return parse_moments(b.data(), b.size()).empty(); };
  Bytes b = good;
  b[8] ^= 1;  // another id
  CHECK(rejected(b));
  b = good;
  b[24] = 2;  // a later version
  CHECK(rejected(b));
  b = good;
  b[26] = 4;  // more than there are
  CHECK(rejected(b));
  b = good;
  b.pop_back();
  CHECK(rejected(b));
  CHECK(parse_moments(nullptr, 0).empty());
}

TEST(moments_box_sorts_and_drops_what_it_cannot_hold) {
  const Bytes b = moments_box({500, -1, 20, 0x1'0000'0000, 20});
  CHECK(parse_moments(b.data(), b.size()) == (Moments{20, 500}));
  Moments many;
  for (int i = 0; i < int(kMostMoments) + 5; ++i) many.push_back(i);
  const Bytes c = moments_box(many);
  const Moments back = parse_moments(c.data(), c.size());
  CHECK_EQ(back.size(), kMostMoments);
  if (!back.empty()) CHECK_EQ(back.front(), int64_t(5));  // the newest are kept
}

TEST(moments_and_track_names_in_one_file) {
  const auto tmp = javil_test::tmp_path(L"moments.mp4");
  const std::vector<std::wstring> names{L"Mix", L"Mic"};
  for (bool names_first : {true, false}) {
    write_all(tmp, small_mp4());
    CHECK(read_moments(tmp).empty());
    if (names_first) CHECK(append_track_names(tmp, names));
    CHECK(append_moments(tmp, kThree));
    if (!names_first) CHECK(append_track_names(tmp, names));
    CHECK(read_moments(tmp) == kThree);
    CHECK(read_track_names(tmp) == names);
  }
  write_all(tmp, small_mp4());  // a clip without sound
  CHECK(append_moments(tmp, kThree));
  CHECK(read_moments(tmp) == kThree);
  CHECK(read_track_names(tmp).empty());
  Bytes open = small_mp4();
  open[3] = 40;  // its box is cut short: the file stays as it was
  write_all(tmp, open);
  CHECK(!append_moments(tmp, kThree));
  CHECK(read_moments(tmp).empty());
  DeleteFileW(tmp.c_str());
}

TEST(moments_within_a_kept_part) {
  const Moments all{1000, 5000, 9000, 20'000};
  CHECK(moments_within(all, 5000, 10'000) == (Moments{0, 4000}));
  CHECK(moments_within(all, 0, 1000) == Moments{});           // the end itself is not in it
  CHECK(moments_within(all, 30'000, 40'000) == Moments{});
  // Pressed just before the save: that second was not buffered yet, so it goes on the clip's last picture.
  CHECK(moments_within({9500, 11'500, 13'000}, 0, 10'000, kMomentGraceMs) == (Moments{9500, 9999}));
  CHECK(moments_within({10'100, 10'200}, 0, 10'000, kMomentGraceMs) == Moments{9999});  // once
}

TEST(moments_next_and_previous) {
  const Moments all{1000, 5000, 9000};
  const auto go = [&](int64_t at, int dir, bool playing = false) { return step_moment(all, 0, 60'000, at, dir, playing); };
  CHECK(go(0, 1) == 1000);
  CHECK(go(1000, 1) == 5000);
  CHECK(go(967, 1) == 5000);  // the picture shown for 1000 began a little before it
  CHECK(!go(9000, 1));
  CHECK(go(9000, -1) == 5000);
  CHECK(go(9040, -1) == 5000);
  CHECK(!go(1000, -1));
  CHECK(go(5600, -1) == 5000);        // paused: back to the one just passed
  CHECK(go(5600, -1, true) == 1000);  // playing: it has run on since the last press
  CHECK(go(7000, -1, true) == 5000);
  CHECK(!step_moment(all, 2000, 8000, 5000, 1, false));  // only inside what the trim keeps
  CHECK(!step_moment(all, 2000, 8000, 5000, -1, false));
  CHECK(!step_moment({}, 0, 60'000, 0, 1, false));
}

TEST(moments_current) {
  const Moments all{1000, 5000};
  CHECK_EQ(moment_at(all, 999), 0);
  CHECK_EQ(moment_at(all, 5400), 1);
  CHECK_EQ(moment_at(all, 3000), -1);
  CHECK_EQ(moment_at({}, 0), -1);
}
