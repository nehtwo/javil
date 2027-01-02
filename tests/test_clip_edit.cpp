#include <windows.h>

#include <set>

#include "check.h"
#include "core/clip_edit.h"

using namespace javil;

namespace {
constexpr Size k1440{2560, 1440};
constexpr ClipShape kClip{k1440, 60, 60'000, 150'000'000, 6};  // 20 Mbps with its sound
bool even_inside(RectI r, Size c) {
  return r.l >= 0 && r.t >= 0 && r.r <= c.w && r.b <= c.h && r.l % 2 == 0 && r.t % 2 == 0 && r.w() % 2 == 0 && r.h() % 2 == 0;
}
}  // namespace

TEST(clip_trim_limits) {
  const ClipTrim t{0, 42'000};
  CHECK(move_start(t, 5000, 42'000) == (ClipTrim{5000, 42'000}));
  CHECK(move_start(t, -5, 42'000) == (ClipTrim{0, 42'000}));
  CHECK(move_start(t, 41'999, 42'000) == (ClipTrim{41'000, 42'000}));
  CHECK(move_end({41'000, 42'000}, 3, 42'000) == (ClipTrim{41'000, 42'000}));
  CHECK(move_end({10'000, 42'000}, 3, 42'000) == (ClipTrim{10'000, 11'000}));
  CHECK(move_end({10'000, 20'000}, 99'000, 42'000) == (ClipTrim{10'000, 42'000}));
  CHECK(move_start({0, 600}, 300, 600) == (ClipTrim{0, 600}) && move_end({0, 600}, 300, 600) == (ClipTrim{0, 600}));
}

TEST(clip_crop_starts_largest_in_the_middle) {
  CHECK(crop_start(CropShape::Off, k1440) == (RectI{0, 0, 2560, 1440}));
  CHECK(crop_start(CropShape::Wide, k1440) == (RectI{0, 0, 2560, 1440}));
  CHECK(crop_start(CropShape::Tall, k1440) == (RectI{874, 0, 1684, 1440}));  // 810 wide
  CHECK(crop_start(CropShape::Square, k1440) == (RectI{560, 0, 2000, 1440}));
  CHECK(crop_start(CropShape::Classic, k1440) == (RectI{320, 0, 2240, 1440}));
  CHECK(crop_start(CropShape::Free, k1440) == (RectI{256, 144, 2304, 1296}));
  CHECK(crop_start(CropShape::Wide, {1080, 1920}) == (RectI{0, 656, 1080, 1264}));
  for (Size c : {Size{1366, 768}, {333, 777}, {2560, 1080}, {130, 130}, {64, 64}})
    for (int s = 0; s <= int(CropShape::Free); ++s) {
      const RectI r = crop_start(CropShape(s), c);
      CHECK(even_inside(r, c) && r.w() > 0 && r.h() > 0);
    }
}

TEST(clip_crop_moves_inside) {
  const RectI r{874, 0, 1684, 1440};
  CHECK(crop_move(r, 101, 50, k1440) == (RectI{974, 0, 1784, 1440}));
  CHECK(crop_move(r, -9999, 0, k1440) == (RectI{0, 0, 810, 1440}));
  CHECK(crop_move(r, 9999, 0, k1440) == (RectI{1750, 0, 2560, 1440}));
}

TEST(clip_crop_corners) {
  const RectI r{400, 400, 1200, 1000};
  CHECK(crop_corner(r, 3, 1401, 1101, CropShape::Free, k1440) == (RectI{400, 400, 1400, 1100}));
  CHECK(crop_corner(r, 0, 100, 200, CropShape::Free, k1440) == (RectI{100, 200, 1200, 1000}));
  CHECK(crop_corner(r, 3, 0, 0, CropShape::Free, k1440) == (RectI{400, 400, 528, 528}));  // 128 a side
  CHECK(crop_corner(r, 1, 9999, -9999, CropShape::Free, k1440) == (RectI{400, 0, 2560, 1000}));
  for (Size c : {k1440, Size{1366, 768}, Size{1080, 1920}})
    for (int s = int(CropShape::Wide); s <= int(CropShape::Free); ++s)
      for (int corner = 0; corner < 4; ++corner)
        for (const auto& [x, y] : {std::pair{-500, -500}, {5000, 5000}, {c.w / 2, c.h / 2}, {c.w / 3, c.h - 7}, {7, c.h / 5}}) {
          const RectI from = crop_start(CropShape(s), c), to = crop_corner(from, corner, x, y, CropShape(s), c);
          CHECK(even_inside(to, c) && to.w() >= kMinCrop && to.h() >= kMinCrop);
          CHECK(corner % 2 ? to.l == from.l : to.r == from.r);
          CHECK(corner / 2 ? to.t == from.t : to.b == from.b);
          const double shape[] = {0, 16.0 / 9, 9.0 / 16, 1, 4.0 / 3};
          if (CropShape(s) != CropShape::Free) CHECK(std::abs(to.w() - to.h() * shape[s]) <= 3.6);
        }
}

TEST(clip_save_original) {
  const SaveTarget all = save_target(SaveSize::Original, 0, kClip, k1440, 60'000, 6);
  CHECK(all.size == k1440 && all.fps == 60 && !all.poor && !all.refused);
  CHECK_EQ(all.video_bps, 20'000'000 - 6 * 192'000);
  CHECK_EQ(all.bytes, 150'000'000u);
  const SaveTarget tall = save_target(SaveSize::Original, 0, kClip, {810, 1440}, 30'000, 1);
  CHECK(tall.size == (Size{810, 1440}));
  CHECK(std::abs(double(tall.video_bps) - 18'848'000.0 * 810 / 2560) < 2);
}

TEST(clip_save_under_20_mb) {
  auto share = [](int64_t s, Size part = k1440) { return save_target(SaveSize::Share, 0, kClip, part, s * 1000, 1); };
  CHECK(share(30).size == (Size{1280, 720}) && share(30).fps == 60);
  CHECK(share(60).size == (Size{1280, 720}) && share(60).fps == 30);
  CHECK(share(120).size == (Size{854, 480}) && share(120).fps == 30);
  CHECK(share(30).sound_bps == kShareSoundBps && share(30).bytes == kShareAim);
  CHECK(!share(200).poor && share(215).poor && !share(215).refused);
  CHECK(!share(7 * 60 + 47).refused && share(7 * 60 + 49).refused);
  CHECK(share(5).size == k1440 && share(5).bytes < 13'000'000);  // no bigger than the original
  for (int64_t s : {1, 5, 10, 30, 45, 90, 180, 400, 1200})
    for (Size part : {k1440, Size{810, 1440}, Size{640, 360}, Size{128, 128}}) {
      const SaveTarget t = share(s, part);
      CHECK(t.size.w <= part.w && t.size.h <= part.h && t.size.w % 2 == 0 && t.size.h % 2 == 0 && t.fps <= 60);
      CHECK(t.bytes <= kShareAim && (t.refused || t.video_bps >= 200'000));
    }
  // One that fits as it is keeps its picture, however few bits it has.
  const SaveTarget still = save_target(SaveSize::Share, 0, {k1440, 60, 60'000, 9'000'000, 1}, {810, 1440}, 20'000, 1);
  CHECK(still.size == (Size{810, 1440}) && still.fps == 60 && !still.poor && !still.refused);
  ClipShape slow = kClip;
  slow.fps = 24;
  CHECK_EQ(save_target(SaveSize::Share, 0, slow, k1440, 120'000, 1).fps, 24);
}

TEST(clip_save_custom) {
  const SizeRange r = custom_range(kClip, k1440, 60'000, 6);
  CHECK(r.lo == 10'140'000 && r.hi == 150'000'000);  // the sound alone is 8.64 MB
  CHECK_EQ(custom_range(kClip, k1440, 20'000, 1).lo, 5'000'000u);
  const SaveTarget t = save_target(SaveSize::Custom, 60'000'000, kClip, k1440, 60'000, 6);
  CHECK(t.bytes == 60'000'000 && t.video_bps == 60'000'000ll * 8 / 60 - 6 * 192'000 && t.sound_bps == kSoundBps);
  CHECK(t.size == (Size{1920, 1080}) && t.fps == 60);
  CHECK_EQ(save_target(SaveSize::Custom, 999'000'000, kClip, k1440, 60'000, 6).bytes, r.hi);
  CHECK_EQ(save_target(SaveSize::Custom, 1, kClip, k1440, 60'000, 6).bytes, r.lo);
  const SizeRange small = custom_range({k1440, 60, 2000, 3'000'000, 1}, k1440, 2000, 1);
  CHECK(small.lo == small.hi);
}

TEST(clip_save_retry) {
  SaveTarget t{{1280, 720}, 60, 5'000'000};
  CHECK(!save_again(t, 20'000'000) && !save_again(t, 100));
  const auto slow = save_again(t, 24'000'000);
  CHECK(slow && slow->video_bps < 4'000'000 && slow->video_bps > 3'500'000);
  CHECK(slow && slow->size == t.size && slow->fps == 30);
  const auto small = slow ? save_again(*slow, 21'000'000) : std::nullopt;
  CHECK(small && small->size == (Size{854, 480}) && small->fps == 30 && small->video_bps < slow->video_bps);
  const auto least = small ? save_again(*small, 21'000'000) : std::nullopt;
  CHECK(least && least->size == (Size{640, 360}));
  // Minutes of noise do not fit at 360 lines, whatever the bitrate.
  const auto last = least ? save_again(*least, 30'000'000) : std::nullopt;
  CHECK(last && last->size == (Size{426, 240}) && last->video_bps < least->video_bps);
  CHECK(last && save_again(*last, 21'000'000)->size == last->size);
  // CUSTOM: a twentieth over is near enough.
  CHECK(!save_again(t, 42'000'000, 40'000'000) && save_again(t, 42'000'001, 40'000'000));
  CHECK(save_again({{200, 200}, 30, 300'000}, 21'000'000)->size == (Size{200, 200}));
}

TEST(clip_export_arguments) {
  auto there_and_back = [](const ExportRequest& r) {
    std::wstring line = export_arguments(r);
    std::vector<std::wstring> parts{L"javil.exe"};
    bool quoted = false, open = false;
    for (wchar_t c : line) {
      if (c == L'"') quoted = !quoted;
      else if (c == L' ' && !quoted) open = false;
      else {
        if (!open) parts.emplace_back();
        open = true;
        parts.back() += c;
      }
    }
    std::vector<const wchar_t*> argv;
    for (const auto& p : parts) argv.push_back(p.c_str());
    const auto back = parse_export(int(argv.size()), argv.data());
    return back && *back == r;
  };
  ExportRequest r{L"C:\\v\\Game One\\a clip.mp4"};
  CHECK(there_and_back(r));
  r.trim = {1500, 9000};
  r.crop = {874, 0, 1684, 1440};
  r.on = {true, true, false};
  r.size = SaveSize::Custom;
  r.custom_bytes = 12'345'678'901;
  CHECK(there_and_back(r));
  r.size = SaveSize::Share;
  r.custom_bytes = 0;
  CHECK(there_and_back(r));
  auto bad = [](std::vector<const wchar_t*> a) {
    a.insert(a.begin(), L"javil.exe");
    return !parse_export(int(a.size()), a.data());
  };
  CHECK(bad({L"--export"}) && bad({L"--export", L""}) && bad({L"--export", L"a.mp4", L"--from"}));
  CHECK(bad({L"--export", L"a.mp4", L"--from", L"x"}) && bad({L"--export", L"a.mp4", L"--from", L"-5"}));
  CHECK(bad({L"--export", L"a.mp4", L"--from", L"9000", L"--until", L"9000"}));
  CHECK(bad({L"--export", L"a.mp4", L"--crop", L"0,0,0,10"}) && bad({L"--export", L"a.mp4", L"--crop", L"1,2,3"}));
  CHECK(bad({L"--export", L"a.mp4", L"--tracks", L"1,2"}) && bad({L"--export", L"a.mp4", L"--tracks", L""}));
  CHECK(bad({L"--export", L"a.mp4", L"--size", L"small"}) && bad({L"--export", L"a.mp4", L"--size", L"custom:"}));
  CHECK(bad({L"--export", L"a.mp4", L"--nothing", L"1"}));
}

TEST(clip_export_room_and_reasons) {
  CHECK(export_has_room(219'200'000, kShareAim) && !export_has_room(219'199'999, kShareAim));
  CHECK(!export_has_room(0, 0) && !export_has_room(UINT64_MAX / 2, UINT64_MAX));
  std::set<std::wstring> said;
  for (int f = int(ExportFailure::NoSpace); f <= int(ExportFailure::Other); ++f) said.insert(export_failed_body(ExportFailure(f)));
  CHECK_EQ(said.size(), 5u);
  CHECK(export_failure(HRESULT_FROM_WIN32(ERROR_DISK_FULL)) == ExportFailure::NoSpace &&
        export_failure(HRESULT_FROM_WIN32(ERROR_HANDLE_DISK_FULL)) == ExportFailure::NoSpace);
  CHECK(export_failure(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) == ExportFailure::Gone &&
        export_failure(HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) == ExportFailure::Gone);
  CHECK(export_failure(E_FAIL) == ExportFailure::Other);
  CHECK(export_failed_body(ExportFailure::TooBig) == L"It came out over 20 MB. Trim it shorter and save again.");
  CHECK(!said.count(L"") && export_failed_title() == L"CLIP NOT SAVED");
  CHECK(export_failed_body(ExportFailure(99)) == export_failed_body(ExportFailure::Other));
}

TEST(clip_edits_what_has_changed) {
  const ClipShape clip{{1920, 1080}, 60, 42'000, 118'000'000, 6};
  const ClipEdits none = no_edits(clip);
  CHECK(none.trim == (ClipTrim{0, 42'000}) && none.on == std::vector<bool>(6, true) && none.shape == CropShape::Off);
  CHECK(!anything_changed(none, clip) && kept_ms(none) == 42'000 && kept_size(none, clip) == clip.size);
  ClipEdits e = none;
  e.trim = move_start(e.trim, 1, clip.ms);
  CHECK(anything_changed(e, clip));
  e = none, e.on[3] = false;
  CHECK(anything_changed(e, clip));
  e = none, e.size = SaveSize::Share;
  CHECK(anything_changed(e, clip));
  e = none, e.shape = CropShape::Free, e.crop = {0, 0, 1920, 1080};
  CHECK(!anything_changed(e, clip));  // a box round all of it
  e.crop.l = 2;
  CHECK(anything_changed(e, clip) && kept_size(e, clip) == (Size{1918, 1080}));
}

TEST(clip_edits_become_a_request) {
  const ClipShape clip{{1920, 1080}, 60, 42'000, 118'000'000, 6};
  ClipEdits e = no_edits(clip);
  CHECK(export_request(L"c.mp4", e, clip) == (ExportRequest{L"c.mp4"}));  // whole, so nothing is asked for
  e.trim = {6'500, 35'500};
  e.shape = CropShape::Tall;
  e.crop = crop_start(e.shape, clip.size);
  e.on[3] = false;
  e.size = SaveSize::Custom;
  e.custom = 1;
  const ExportRequest r = export_request(L"c.mp4", e, clip);
  CHECK(r.trim == e.trim && r.crop == e.crop && r.on == e.on && r.size == SaveSize::Custom);
  CHECK_EQ(r.custom_bytes, edit_range(e, clip).lo);  // never under what it can be set to
  CHECK(edit_target(e, clip).bytes == r.custom_bytes);
  e.trim.to = 42'000;
  CHECK_EQ(export_request(L"c.mp4", e, clip).trim.to, 0);  // to its end, wherever that is
  // UNDER 20 MB mixes what is ticked into one track.
  e.size = SaveSize::Share;
  CHECK(edit_target(e, clip).sound_bps == kShareSoundBps && edit_target(e, clip).bytes <= kShareAim);
}

TEST(clip_longest_under_20_mb) {
  const ClipShape clip{{1920, 1080}, 60, 3'600'000, 9'000'000'000, 2};
  for (int tracks : {0, 1}) {
    const int64_t ms = share_longest_ms(tracks);
    CHECK_EQ(ms % 1000, 0);
    CHECK(!save_target(SaveSize::Share, 0, clip, clip.size, ms, tracks).refused);
    CHECK(save_target(SaveSize::Share, 0, clip, clip.size, ms + 1001, tracks).refused);
  }
  CHECK(share_longest_ms(0) > share_longest_ms(1));
}

TEST(clip_save_size_text) {
  CHECK(save_size_text(19'200'000) == L"19.2 MB" && save_size_text(99'949'999) == L"99.9 MB");
  CHECK(save_size_text(99'950'000) == L"100 MB" && save_size_text(118'400'000) == L"118 MB");
  CHECK(save_size_text(1'250'000'000) == L"1.3 GB" && save_size_text(0) == L"0.1 MB");
}

TEST(clip_edit_leftovers) {
  CHECK(is_edit_part_name(L"a clip edit.mp4.javil-part") && is_edit_part_name(L"x EDIT 12.MP4.JAVIL-PART"));
  CHECK(is_edit_part_name(L"javil_2027-01-03_00-00-10.mp4.javil-part") && is_edit_part_name(L"javil_2027-01-03_00-00-10 2.mp4.javil-part"));  // from a session
  CHECK(!is_edit_part_name(L"javil_2027-01-03.mp4.javil-part"));
  CHECK(!is_edit_part_name(L"a clip edit.mp4.part") && !is_edit_part_name(L"a clip edit.mp4"));
  CHECK(!is_edit_part_name(L"a clip.mp4.javil-part") && !is_edit_part_name(L" edit.mp4.javil-part"));
  CHECK(!is_edit_part_name(L"a edit 2x.mp4.javil-part") && !is_edit_part_name(L"a edit .mp4.javil-part"));
}

TEST(clip_sound_plan) {
  using V = std::vector<bool>;
  CHECK(sound_plan(6, V(6, true), true).after == (std::vector<int>{1, 2, 3, 4, 5}));
  CHECK(sound_plan(6, {true, true, true, false, true, true}, true).after == (std::vector<int>{1, 2, 4, 5}));
  CHECK_EQ(sound_plan(6, {true, true, true, false, true, true}, false).count(), 1);
  CHECK_EQ(sound_plan(6, {true, false, false, false, false, false}, true).count(), 0);
  CHECK_EQ(sound_plan(1, {true}, true).count(), 1);
  CHECK_EQ(sound_plan(1, {false}, true).count(), 0);
  CHECK_EQ(sound_plan(2, {true, true}, true).count(), 2);
  CHECK_EQ(sound_plan(2, {false, true}, true).count(), 0);
  CHECK_EQ(sound_plan(0, {}, true).count(), 0);
}

TEST(clip_edit_names) {
  std::set<std::wstring> there;
  auto name = [&](const wchar_t* p) { return edit_name(p, [&](const std::wstring& f) { return there.count(f) > 0; }); };
  CHECK(name(L"C:\\v\\clip replay.mp4") == L"C:\\v\\clip replay edit.mp4");
  there = {L"C:\\v\\a edit.mp4"};
  CHECK(name(L"C:\\v\\a.mp4") == L"C:\\v\\a edit 2.mp4" && name(L"C:\\v\\a edit.mp4") == L"C:\\v\\a edit 2.mp4");
  there.insert(L"C:\\v\\a edit 2.mp4");
  CHECK(name(L"C:\\v\\a.mp4") == L"C:\\v\\a edit 3.mp4" && name(L"C:\\v\\a edit 2.mp4") == L"C:\\v\\a edit 3.mp4");
  CHECK(name(L"C:\\v\\credit.MP4") == L"C:\\v\\credit edit.mp4" && name(L"C:\\v.x\\b edit x.mp4") == L"C:\\v.x\\b edit x edit.mp4");
}
