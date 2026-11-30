#include <set>

#include "check.h"
#include "core/format.h"

using namespace javil;

static const SYSTEMTIME t{2026, 11, 0, 30, 14, 3, 22, 0};

TEST(clip_names) {
  CHECK(clip_filename(t) == L"javil_2026-11-30_14-03-22.mp4");
}
TEST(unique_clip_path_suffix) {
  std::set<std::wstring> taken{L"D:\\v\\javil_2026-11-30_14-03-22.mp4", L"D:\\v\\javil_2026-11-30_14-03-22_2.mp4"};
  CHECK(unique_clip_path(L"D:\\v", t, [&](auto& p) { return taken.count(p) > 0; }) ==
        L"D:\\v\\javil_2026-11-30_14-03-22_3.mp4");
}
TEST(durations_sizes) {
  CHECK(format_duration(42000) == L"00:42");
  CHECK(format_duration(600000) == L"10:00");
  CHECK(format_duration(3723000) == L"1:02:03");
  CHECK(format_duration(13LL * 3600 * 1000) == L"13:00:00");
  CHECK(format_size(512 * 1024) == L"512 KB");
  CHECK(format_size(38ull * 1024 * 1024) == L"38 MB");
  CHECK(format_size(1288490188ull) == L"1.2 GB");
}
TEST(saved_body_copy) {
  SavedInfo i{L"D:\\v\\javil_2026-11-30_14-03-22.mp4", 42000, 38ull * 1024 * 1024, MicBlocked | StepDown, 1706, 480, 30};
  CHECK(saved_body(i) == L"javil_2026-11-30_14-03-22.mp4 ... 00:42 ... 38 MB\n"
                         L"Microphone blocked by Windows privacy settings. Recorded without it.\n"
                         L"Too big for this graphics card. Recorded at 1706 \u00D7 480, 30 fps.");
}
TEST(titles_and_failed_copy) {
  CHECK(saved_title() == L"CLIP SAVED");
  CHECK(failed_title() == L"RECORDING FAILED");
  CHECK(failed_body() == L"Recorder stopped unexpectedly. Try again.");
}
TEST(save_dir_fallback) {
  auto ok = [](auto& d) { return d != L"E:\\gone"; };
  auto a = choose_save_dir(L"E:\\gone", L"C:\\V\\javil", ok);
  CHECK(a.dir == L"C:\\V\\javil" && a.fell_back);
  auto b = choose_save_dir(L"", L"C:\\V\\javil", ok);
  CHECK(b.dir == L"C:\\V\\javil" && !b.fell_back);
  auto c = choose_save_dir(L"D:\\clips", L"C:\\V\\javil", ok);
  CHECK(c.dir == L"D:\\clips" && !c.fell_back);
}
TEST(ensure_dir_creates_nested) {
  std::wstring base = javil_test::tmp_path(L"fmt");
  std::wstring nested = base + L"\\a\\b";
  CHECK(ensure_dir(nested));
  CHECK(GetFileAttributesW(nested.c_str()) != INVALID_FILE_ATTRIBUTES);
  CHECK(!ensure_dir(L"Z:\\definitely\\not\\here\\javil"));
}
TEST(default_dir_ends_with_javil) {
  std::wstring d = default_save_dir();
  CHECK(d.size() > 6 && d.substr(d.size() - 6) == L"\\javil");
}
