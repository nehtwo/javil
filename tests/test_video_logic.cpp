#include "check.h"
#include "core/format.h"
#include "core/settings.h"
#include "core/video_logic.h"

using namespace javil;

TEST(video_tick_at) {
  const int64_t start = 1'000'000, freq = 10'000'000;  // 10 MHz QPC
  CHECK_EQ(tick_at(start - 1, start, freq, 60), -1);
  CHECK_EQ(tick_at(start, start, freq, 60), 0);
  CHECK_EQ(tick_at(start + 166'666, start, freq, 60), 0);  // tick 1 is due at 166'666.67
  CHECK_EQ(tick_at(start + 166'667, start, freq, 60), 1);
  CHECK_EQ(tick_at(start + freq * 5, start, freq, 60), 300);
  CHECK_EQ(tick_at(start + freq * 3600, start, freq, 120), 432'000);  // no overflow after an hour
}

TEST(video_tick_due_qpc) {
  const int64_t start = 500, freq = 10'000'000;
  CHECK_EQ(tick_due_qpc(0, start, freq, 60), 500);
  CHECK_EQ(tick_due_qpc(1, start, freq, 60), 500 + 166'667);  // rounded up: never before the tick
  CHECK_EQ(tick_due_qpc(3, start, freq, 30), 500 + 1'000'000);
  for (int64_t k : {1, 7, 59, 61, 1000}) CHECK_EQ(tick_at(tick_due_qpc(k, start, freq, 60), start, freq, 60), k);
}

TEST(video_tick_times) {
  CHECK_EQ(tick_time_100ns(0, 60), 0);
  CHECK_EQ(tick_time_100ns(1, 60), 166'666);
  CHECK_EQ(tick_time_100ns(60, 60), 10'000'000);
  CHECK_EQ(tick_time_100ns(3, 30), 1'000'000);
  CHECK_EQ(tick_duration_100ns(60), 166'666);
  CHECK_EQ(tick_duration_100ns(24), 416'666);
}

TEST(video_monitor_copy_inside) {
  // Monitor at (2560,0) 1920x1080; target 100x50 inside it.
  auto c = monitor_copy({2560, 0, 4480, 1080}, {2660, 10, 2760, 60}, {1920, 1080});
  CHECK(c && c->src == RectI{100, 10, 200, 60} && c->dst == PointI{0, 0});
}

TEST(video_monitor_copy_spanning) {
  const RectI target{2000, 100, 3000, 700};
  auto left = monitor_copy({0, 0, 2560, 1440}, target, {2560, 1440});
  CHECK(left && left->src == RectI{2000, 100, 2560, 700} && left->dst == PointI{0, 0});
  auto right = monitor_copy({2560, 0, 4480, 1080}, target, {1920, 1080});
  CHECK(right && right->src == RectI{0, 100, 440, 700} && right->dst == PointI{560, 0});
}

TEST(video_monitor_copy_negative_origin_and_clamp) {
  // Monitor left of the primary; its frame texture is smaller than its bounds (mode change in flight).
  auto c = monitor_copy({-1920, -200, 0, 880}, {-1000, 0, 500, 600}, {1600, 900});
  CHECK(c && c->src == RectI{920, 200, 1600, 800} && c->dst == PointI{0, 0});
  CHECK(!monitor_copy({0, 0, 100, 100}, {200, 200, 300, 300}, {100, 100}));
  CHECK(!monitor_copy({0, 0, 1000, 1000}, {900, 900, 1000, 1000}, {800, 800}));  // overlap lies past the texture
}

TEST(video_parse_target_monitor) {
  auto t = parse_target_spec(L"monitor:1");
  CHECK(t && t->kind == TargetSpec::Kind::Monitor && t->monitor == 1);
  CHECK(!parse_target_spec(L"monitor:"));
  CHECK(!parse_target_spec(L"monitor:-1"));
  CHECK(!parse_target_spec(L"monitor:1x"));
}

TEST(video_parse_target_rect) {
  auto t = parse_target_spec(L"rect:100,100,701,501");
  CHECK(t && t->kind == TargetSpec::Kind::Rect && t->rect == RectI{100, 100, 701, 501});
  auto n = parse_target_spec(L"rect:-1920,-10,0,500");
  CHECK(n && n->rect == RectI{-1920, -10, 0, 500});
  CHECK(!parse_target_spec(L"rect:100,100,100,501"));  // empty
  CHECK(!parse_target_spec(L"rect:100,100,701"));
  CHECK(!parse_target_spec(L"rect:100,100,701,501,3"));
  CHECK(!parse_target_spec(L"rect:a,100,701,501"));
}

TEST(video_parse_target_window) {
  auto t = parse_target_spec(L"window:1A2b");
  CHECK(t && t->kind == TargetSpec::Kind::Window && t->hwnd == 0x1A2B);
  auto p = parse_target_spec(L"window:0x00030F2C");
  CHECK(p && p->hwnd == 0x30F2C);
  CHECK(!parse_target_spec(L"window:0"));
  CHECK(!parse_target_spec(L"window:zz"));
  CHECK(!parse_target_spec(L"screen:0"));
  CHECK(!parse_target_spec(L""));
}

TEST(video_format_record_result) {
  CHECK(format_record_result(L"C:\\v\\a.mp4", {1920, 1080}, 60, 0x24, true) ==
        L"saved=C:\\v\\a.mp4 out=1920x1080 fps=60 warnings=0x24 audio=1");
  CHECK(format_record_result(L"b.mp4", {600, 400}, 30, 0, false) ==
        L"saved=b.mp4 out=600x400 fps=30 warnings=0x0 audio=0");
}

TEST(resolution_keys) {
  CHECK(resolution_from_key(L"original") == ResolutionCap::Original);
  CHECK(resolution_from_key(L"2160") == ResolutionCap::P2160);
  CHECK(resolution_from_key(L"1080") == ResolutionCap::P1080);
  CHECK(resolution_from_key(L"480") == ResolutionCap::P480);
  CHECK(!resolution_from_key(L"1081"));
  CHECK(!resolution_from_key(L""));
}

TEST(video_catch_up_from) {
  CHECK_EQ(catch_up_from(10, 10, 8), 10);  // on time
  CHECK_EQ(catch_up_from(10, 13, 8), 10);  // three late ticks repeat the latest frame
  CHECK_EQ(catch_up_from(10, 18, 8), 10);
  CHECK_EQ(catch_up_from(10, 19, 8), 19);  // too far behind: no backlog, jump to now
  CHECK_EQ(catch_up_from(0, 21, -1), 0);   // start-up: every tick since qpc_start
}

TEST(video_write_failure_warning) {
  // DiskFull only when the disk really is full; any other failed write or blit is WriteFailed.
  CHECK_EQ(write_failure_warning(int32_t(0x80070070), false), uint32_t(DiskFull));  // ERROR_DISK_FULL
  CHECK_EQ(write_failure_warning(int32_t(0x80070027), false), uint32_t(DiskFull));  // ERROR_HANDLE_DISK_FULL
  CHECK_EQ(write_failure_warning(int32_t(0x80004005), false), uint32_t(WriteFailed));  // E_FAIL
  CHECK_EQ(write_failure_warning(int32_t(0x887A0005), false), uint32_t(WriteFailed));  // DXGI_ERROR_DEVICE_REMOVED
  CHECK_EQ(write_failure_warning(int32_t(0x80004005), true), uint32_t(DiskFull));  // E_FAIL with the disk low
  CHECK_EQ(write_failure_warning(0, true), 0u);                                     // S_OK
  CHECK_EQ(write_failure_warning(1, false), 0u);                                    // S_FALSE: a skipped tick
}

TEST(video_encoder_capability_errors) {  // these step the choice down; anything else goes to the software encoder
  for (uint32_t hr : {0xC00D36B4u /* MF_E_INVALIDMEDIATYPE */, 0xC00D36BDu /* MF_E_INVALIDTYPE */,
                      0xC00D5212u /* MF_E_TOPO_CODEC_NOT_FOUND */, 0x80070057u /* E_INVALIDARG */,
                      0xC00D36B7u /* MF_E_UNSUPPORTED_REPRESENTATION */, 0xC00D3E98u /* MF_E_UNSUPPORTED_FORMAT */,
                      0xC00D36D0u /* MF_E_UNSUPPORTED_RATE */, 0xC00D6D76u /* MF_E_UNSUPPORTED_D3D_TYPE */,
                      0xC00D3709u /* MF_E_UNSUPPORTED_MEDIATYPE_AT_D3D_FEATURE_LEVEL */})
    CHECK(is_encoder_capability_error(int32_t(hr)));
  for (uint32_t hr : {0x80004005u /* E_FAIL */, 0x8007000Eu /* E_OUTOFMEMORY */, 0x80070005u /* E_ACCESSDENIED */,
                      0x887A0005u /* DXGI_ERROR_DEVICE_REMOVED */, 0xC00D36B2u /* MF_E_INVALIDREQUEST */, 0u, 1u})
    CHECK(!is_encoder_capability_error(int32_t(hr)));
}
