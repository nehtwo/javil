#include <cstring>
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
TEST(replay_clip_filename_tag) {
  CHECK(replay_clip_filename(t) == L"javil_2026-11-30_14-03-22 replay.mp4");
}
TEST(unique_replay_clip_path_bumps) {
  std::set<std::wstring> taken{L"D:\\v\\javil_2026-11-30_14-03-22 replay.mp4"};
  auto exists = [&](auto& p) { return taken.count(p) > 0; };
  CHECK(unique_replay_clip_path(L"D:\\v", t, exists) == L"D:\\v\\javil_2026-11-30_14-03-22 replay_2.mp4");
  taken.clear();
  CHECK(unique_replay_clip_path(L"D:\\v", t, exists) == L"D:\\v\\javil_2026-11-30_14-03-22 replay.mp4");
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
  const std::wstring unexpected = L"Recorder stopped unexpectedly. Click for javil.log, which says why.";
  CHECK(failed_body(0) == unexpected);               // a crash: no result at all
  CHECK(failed_body(RecorderFailed) == unexpected);  // no cause given
}
TEST(failed_body_names_the_cause) {
  CHECK(failed_body(RecorderFailed | MediaMissing) ==
        L"Media Feature Pack is missing. Install it from Settings > Apps > Optional features.");
  CHECK(failed_body(RecorderFailed | GpuFailed) ==
        L"Graphics capture is not available here. Update the graphics driver.");
  CHECK(failed_body(RecorderFailed | SaveFailed) == L"Can't write to the save folder. Pick another in Settings.");
  CHECK(failed_body(RecorderFailed | WindowClosed) == L"Window closed. Recording stopped.");
  CHECK(failed_body(RecorderFailed | DiskFull | WriteFailed) ==
        L"Disk full. Saved what fit.\nEncoder stopped. Saved what was recorded.");
  // Lines that only describe a saved clip are left out of a failure; StepDown has no size to show.
  CHECK(failed_body(RecorderFailed | SaveDirFallback | Hdr | MicBlocked | StepDown | AudioFailed | AppNotRunning) ==
        L"Recorder stopped unexpectedly. Click for javil.log, which says why.");
  CHECK(failed_body(RecorderFailed | Hdr | GpuFailed) ==
        L"Graphics capture is not available here. Update the graphics driver.");
}
TEST(saved_body_write_failed_line) {
  SavedInfo i{L"C:\\v\\a.mp4", 1000, 1024, WriteFailed | RecorderFailed, 1280, 720, 30};
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 1 KB\nEncoder stopped. Saved what was recorded.");
}
TEST(warning_bits_are_distinct) {
  CHECK_EQ(uint32_t(MediaMissing), 1024u);
  CHECK_EQ(uint32_t(WriteFailed), 2048u);
  CHECK_EQ(uint32_t(GpuFailed), 4096u);
  CHECK_EQ(uint32_t(SaveFailed), 8192u);
}
TEST(balloon_body_fits_255) {
  CHECK(clamp_balloon_body(L"short", 255) == L"short");
  const std::wstring l1(100, L'a'), l2(100, L'b'), l3(100, L'c');
  // Whole first lines are kept, then "...".
  CHECK(clamp_balloon_body(l1 + L"\n" + l2 + L"\n" + l3, 255) == l1 + L"\n" + l2 + L"\n...");
  CHECK(clamp_balloon_body(std::wstring(300, L'x'), 255) == std::wstring(252, L'x') + L"...");  // one long line
  const std::wstring exact(255, L'y');
  CHECK(clamp_balloon_body(exact, 255) == exact);
  // Every warning at once still fits a balloon.
  SavedInfo all{L"C:\\v\\javil_2026-11-30_14-03-22_12.mp4", 3723000, 5ull << 30, 0xFFFFu, 7680, 4320, 120};
  CHECK(saved_body(all).size() <= 255);
  CHECK(saved_body(all).substr(saved_body(all).size() - 3) == L"...");
  CHECK(failed_body(0xFFFFu).size() <= 255);
}
TEST(save_dir_fallback) {
  auto ok = [](auto& d) { return d != L"E:\\gone"; };
  auto a = choose_save_dir(L"E:\\gone", L"C:\\V\\javil", ok);
  CHECK(a.dir == L"C:\\V\\javil" && a.fell_back && a.usable);
  auto b = choose_save_dir(L"", L"C:\\V\\javil", ok);
  CHECK(b.dir == L"C:\\V\\javil" && !b.fell_back && b.usable);
  auto c = choose_save_dir(L"D:\\clips", L"C:\\V\\javil", ok);
  CHECK(c.dir == L"D:\\clips" && !c.fell_back && c.usable);
}
TEST(save_dir_nothing_writable) {  // the folder and the default both refuse: SaveFailed, not a fallback
  auto none = [](auto&) { return false; };
  auto a = choose_save_dir(L"E:\\gone", L"C:\\V\\javil", none);
  CHECK(!a.usable);
  auto b = choose_save_dir(L"", L"C:\\V\\javil", none);
  CHECK(!b.usable && !b.fell_back);
}
TEST(game_folder_name_cleans) {
  CHECK(game_folder_name(L"Fortnite") == L"Fortnite");
  CHECK(game_folder_name(L"League of Legends") == L"League of Legends");
  CHECK(game_folder_name(L"Game: Name?") == L"Game Name");
  CHECK(game_folder_name(L"Tab\there") == L"Tabhere");
  CHECK(game_folder_name(L"  Dots.. ") == L"Dots");
  CHECK(game_folder_name(L"con") == L"con_");
  CHECK(game_folder_name(L"NUL.txt") == L"NUL_.txt");
  CHECK(game_folder_name(L"COM7") == L"COM7_");
  CHECK(game_folder_name(L"Console") == L"Console");
  CHECK(game_folder_name(L"..\\..").empty());  // never up a folder
  CHECK(game_folder_name(L"???").empty());
  CHECK(game_folder_name(L"").empty());
}
TEST(game_folder_name_is_cut_at_64) {
  CHECK_EQ(game_folder_name(std::wstring(300, L'a')).size(), size_t(64));
  CHECK(game_folder_name(std::wstring(63, L'a') + L". more") == std::wstring(63, L'a'));  // no dot left at the end
  CHECK(game_folder_name(std::wstring(63, L'a') + L"\xD83D\xDE00") == std::wstring(63, L'a'));  // no half character
}
TEST(clip_dir_falls_back) {
  const auto yes = [](const std::wstring&) { return true; };
  const auto no = [](const std::wstring&) { return false; };
  CHECK(clip_dir(L"C:\\v", L"Fortnite", yes) == L"C:\\v\\Fortnite");
  CHECK(clip_dir(L"C:\\", L"Fortnite", yes) == L"C:\\Fortnite");
  CHECK(clip_dir(L"C:\\v", L"Fortnite", no) == L"C:\\v");
  CHECK(clip_dir(L"C:\\v", L"", yes) == L"C:\\v");
}
TEST(clip_dir_leaves_room_for_the_clip_name) {
  bool asked = false;
  const auto ensure = [&](const std::wstring&) { return asked = true; };
  // folder + "\\Game\\" + 48 characters may be 259 in all: 205 fits, 206 does not
  const std::wstring fits = L"C:\\" + std::wstring(202, L'd'), deep = fits + L"d";
  CHECK(clip_dir(deep, L"Game", ensure) == deep);
  CHECK(!asked);  // and no folder was made
  CHECK(clip_dir(fits, L"Game", ensure) == fits + L"\\Game");
}
// Only a folder clip_dir made itself may be removed again when nothing was saved in it: the user may have made the
// game's folder, as a link to another drive even, and RemoveDirectory takes a link whatever is behind it.
TEST(clip_dir_says_if_it_made_the_folder) {
  const std::wstring base = javil_test::tmp_path(L"clip-dir-made");
  CHECK(ensure_dir(base));
  bool made = false;
  const std::wstring dir = clip_dir(base, L"Game", ensure_dir, &made);
  CHECK(dir == base + L"\\Game" && made);
  CHECK(clip_dir(base, L"Game", ensure_dir, &made) == dir && !made);  // it was there
  made = true;
  CHECK(clip_dir(base, L"", ensure_dir, &made) == base && !made);
  made = true;
  CHECK(clip_dir(base, L"Other", [](const std::wstring&) { return false; }, &made) == base && !made);
  RemoveDirectoryW(dir.c_str());
  RemoveDirectoryW(base.c_str());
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

TEST(base64_encode_known_values) {
  auto enc = [](const char* s) { return base64_encode(std::vector<uint8_t>(s, s + std::strlen(s))); };
  CHECK(enc("") == "");
  CHECK(enc("f") == "Zg==");
  CHECK(enc("fo") == "Zm8=");
  CHECK(enc("foo") == "Zm9v");
  CHECK(enc("foobar") == "Zm9vYmFy");
  CHECK(base64_encode({0x89, 'P', 'N', 'G', 0xFF}) == "iVBOR/8=");
}

TEST(saved_body_camera_warnings) {
  SavedInfo i{L"a.mp4", 1000, 2048, CameraBlocked, 1920, 1080, 30};
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 2 KB\nCamera blocked by Windows privacy settings. Recorded without it.");
  i.warnings = CameraFailed;
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 2 KB\nCamera not available. Recorded without it.");
  i.warnings = MicFallback;
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 2 KB\nChosen microphone not found. Recorded with the default.");
  CHECK(failed_body(RecorderFailed | CameraBlocked | CameraFailed | MicFallback) ==
        L"Recorder stopped unexpectedly. Click for javil.log, which says why.");
}

TEST(saved_body_drawing_failed) {
  CHECK_EQ(uint32_t(DrawingFailed), 131072u);
  SavedInfo i{L"a.mp4", 1000, 2048, DrawingFailed, 1920, 1080, 30};
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 2 KB\nDrawing could not be added to the recording.");
  // Listed after the others, like every warning bit.
  i.warnings = CameraFailed | DrawingFailed;
  CHECK(saved_body(i) == L"a.mp4 ... 00:01 ... 2 KB\nCamera not available. Recorded without it.\n"
                         L"Drawing could not be added to the recording.");
  // Not a cause of a failed recording.
  CHECK(failed_body(RecorderFailed | DrawingFailed) ==
        L"Recorder stopped unexpectedly. Click for javil.log, which says why.");
}

TEST(wrap_words_breaks_at_spaces) {
  using V = std::vector<std::wstring>;
  CHECK(wrap_words(L"BLOCKED: WINDOWS PRIVACY", 18) == (V{L"BLOCKED: WINDOWS", L"PRIVACY"}));
  CHECK(wrap_words(L"FITS", 18) == (V{L"FITS"}));
  CHECK(wrap_words(L"ABCD EFGH", 9) == (V{L"ABCD EFGH"}));  // exactly full
  CHECK(wrap_words(L"ABCD EFGH", 8) == (V{L"ABCD", L"EFGH"}));
  CHECK(wrap_words(L"", 18).empty());
}
TEST(wrap_words_cuts_a_long_word) {
  using V = std::vector<std::wstring>;
  CHECK(wrap_words(L"ABCDEFGH IJ", 5) == (V{L"ABCDE", L"FGH", L"IJ"}));
  CHECK(wrap_words(L"AB", 0) == (V{L"A", L"B"}));  // never stuck
}
