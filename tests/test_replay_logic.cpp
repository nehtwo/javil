#include "check.h"
#include "core/replay_logic.h"

using namespace javil;

namespace {
bool within5(uint64_t v, double want) { return double(v) >= want * 0.95 && double(v) <= want * 1.05; }
}  // namespace

TEST(replay_minutes_clamp) {
  CHECK_EQ(clamp_replay_minutes(0), 10);
  CHECK_EQ(clamp_replay_minutes(-3), 10);
  CHECK_EQ(clamp_replay_minutes(61), 10);
  CHECK_EQ(clamp_replay_minutes(1), 1);
  CHECK_EQ(clamp_replay_minutes(37), 37);
  CHECK_EQ(clamp_replay_minutes(60), 60);
  CHECK(is_replay_preset(5) && is_replay_preset(10) && is_replay_preset(20));
  CHECK(!is_replay_preset(15) && !is_replay_preset(37));
}

TEST(replay_estimate_20min_1080p60) {
  const Size hd{1920, 1080};
  CHECK(within5(replay_estimate_bytes(hd, 60, Quality::Standard, 20), 2.2e9));
  CHECK(within5(replay_estimate_bytes(hd, 60, Quality::High, 20), 3.7e9));
  CHECK(within5(replay_estimate_bytes(hd, 60, Quality::Max, 20), 6.0e9));
}

TEST(replay_estimate_label_formats) {
  CHECK(replay_estimate_label(3750000000ull) == L"ABOUT 3.8 GB ON DISK");
  CHECK(replay_estimate_label(3649000000ull) == L"ABOUT 3.6 GB ON DISK");
  CHECK(replay_estimate_label(1000000000ull) == L"ABOUT 1.0 GB ON DISK");
  CHECK(replay_estimate_label(850000000ull) == L"ABOUT 850 MB ON DISK");
  CHECK(replay_estimate_label(999400000ull) == L"ABOUT 999 MB ON DISK");
  CHECK(replay_estimate_label(0) == L"ABOUT 0 MB ON DISK");
}

TEST(replay_estimate_size_caps_to_primary) {
  const Size p4k{3840, 2160};
  CHECK((replay_estimate_size(ResolutionCap::Original, p4k) == p4k));
  CHECK((replay_estimate_size(ResolutionCap::P1080, p4k) == Size{1920, 1080}));
  CHECK((replay_estimate_size(ResolutionCap::P2160, Size{1920, 1080}) == Size{1920, 1080}));  // never upscales
}

TEST(replay_space_checks) {
  const uint64_t est = 2000000000ull;
  CHECK(replay_start_space_ok(2 * est + 1000000000ull, est));
  CHECK(!replay_start_space_ok(2 * est + 1000000000ull - 1, est));
  const uint64_t cut = 500000000ull, pad = 256ull * 1024 * 1024;
  CHECK(replay_save_space_ok(cut + pad, cut));
  CHECK(!replay_save_space_ok(cut + pad - 1, cut));
}

TEST(replay_save_space_both_drives) {
  const uint64_t cut = 500000000ull, pad = 256ull * 1024 * 1024, floor = 200ull * 1024 * 1024;
  const uint64_t buffer_need = cut + floor + pad, save_need = cut + pad;
  CHECK(replay_save_space_ok(buffer_need, save_need, false, cut));
  CHECK(!replay_save_space_ok(buffer_need - 1, save_need, false, cut));  // the cut would not fit beside the buffer
  CHECK(!replay_save_space_ok(buffer_need, save_need - 1, false, cut));  // the clip would not fit
  CHECK(replay_save_space_ok(buffer_need + save_need, 0, true, cut));    // one drive: both at once
  CHECK(!replay_save_space_ok(buffer_need + save_need - 1, ~0ull, true, cut));
  CHECK(!replay_save_space_ok(2 * cut, 2 * cut, true, cut));
}

TEST(replay_tooltip_cut) {
  CHECK(replay_tooltip_on(L"Game") == L"REPLAY ON \u2014 Game");
  const std::wstring longname(300, L'x');
  const std::wstring t = replay_tooltip_on(longname);
  CHECK_EQ(t.size(), (size_t)127);
  CHECK(t.substr(0, 12) == L"REPLAY ON \u2014 ");
  CHECK(t.substr(t.size() - 3) == L"...");
  const std::wstring exact(127 - 12, L'y');  // fits exactly: untouched
  CHECK(replay_tooltip_on(exact) == L"REPLAY ON \u2014 " + exact);
}
