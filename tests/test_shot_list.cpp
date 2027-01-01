#include <windows.h>

#include <string>
#include <vector>

#include "check.h"
#include "core/format.h"
#include "core/shot_list.h"
#include "made_files.h"

using namespace javil;
using javil_test::Folder;
using javil_test::put;

namespace {

ClipFile shot(const wchar_t* name) { return {std::wstring(L"x\\") + name, L"", name}; }
bool lists(const std::vector<ClipFile>& v, const wchar_t* name) {
  for (const ClipFile& c : v)
    if (c.name == name) return true;
  return false;
}

}  // namespace

TEST(shot_names) {
  CHECK(is_shot(L"javil-2027-01-01-120000.png") && is_shot(L"JAVIL-2.GIF") && is_shot(L"javil-my own name.png"));
  for (const wchar_t* no : {L"holiday.png", L"javil.png", L"javil-a.jpg", L"javil-a.png.part", L"my javil-a.png", L"javil-", L".png"})
    CHECK(!is_shot(no));
  CHECK(is_gif(shot(L"javil-1.GIF")) && !is_gif(shot(L"javil-1.png")));
  CHECK(shots_dir(L"C:\\Videos") == L"C:\\Videos\\Screenshots" && shots_dir(L"D:\\") == L"D:\\Screenshots");
}

TEST(scan_shots_both_folders) {
  Folder f(L"shots_find"), away(L"shots_away");
  const std::wstring in = shots_dir(f.dir), game = f.dir + L"\\Game";
  CreateDirectoryW(in.c_str(), nullptr);
  CreateDirectoryW(game.c_str(), nullptr);
  put(f.dir + L"\\javil-old.png", 500);
  put(in + L"\\javil-new.png", 50);
  put(in + L"\\javil-mid.gif", 100);
  put(in + L"\\holiday.png");
  put(in + L"\\clip.mp4");  // a game of that name
  put(f.dir + L"\\clip.mp4");
  put(game + L"\\javil-deep.png");
  const auto v = scan_shots(f.dir, {});
  CHECK_EQ(v.size(), size_t(3));
  CHECK(v[0].name == L"javil-new.png" && v[1].name == L"javil-mid.gif" && v[2].name == L"javil-old.png");
  CHECK(v[0].path == in + L"\\javil-new.png" && v[2].path == f.dir + L"\\javil-old.png");
  CHECK_EQ(scan_clips(f.dir, {}).size(), size_t(2));
  CHECK(scan_shots(f.dir + L"\\none", {}).empty() && scan_shots(L"", {}).empty());
}

TEST(scan_shots_follows_no_link) {
  Folder f(L"shots_link"), away(L"shots_linked");
  put(away.dir + L"\\javil-a.png");
  CHECK_EQ(_wsystem((L"mklink /J \"" + shots_dir(f.dir) + L"\" \"" + away.dir + L"\" >nul").c_str()), 0);
  put(f.dir + L"\\javil-b.png");
  // Windows makes a link to a file only for some users, so this part may have nothing to look at.
  CreateSymbolicLinkW((f.dir + L"\\javil-c.png").c_str(), (away.dir + L"\\javil-a.png").c_str(),
                      SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
  const auto v = scan_shots(f.dir, {});
  CHECK(v.size() == 1 && lists(v, L"javil-b.png"));
}

TEST(scan_shots_skips_one_being_written) {
  Folder f(L"shots_busy");
  const std::wstring path = f.dir + L"\\javil-a.gif";
  put(path);
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  CHECK(scan_shots(f.dir, {}).empty());
  CloseHandle(h);
  CHECK_EQ(scan_shots(f.dir, {}).size(), size_t(1));
}

TEST(shot_groups) {
  const std::vector<ClipFile> v{shot(L"javil-5.png"), shot(L"javil-4.gif"), shot(L"javil-3.png"), shot(L"javil-2.GIF"), shot(L"javil-1.png")};
  CHECK(shots_of(v, ShotGroup::All) == (std::vector<size_t>{0, 1, 2, 3, 4}));
  CHECK(shots_of(v, ShotGroup::Pictures) == (std::vector<size_t>{0, 2, 4}));
  CHECK(shots_of(v, ShotGroup::Gifs) == (std::vector<size_t>{1, 3}));
}

TEST(shot_places) {
  std::vector<ClipFile> v;
  for (int i = 0; i < 30; ++i) v.push_back(shot((L"javil-" + std::to_wstring(i) + (i % 2 ? L".gif" : L".png")).c_str()));
  ShotPlace p = move_shot({}, v, 1);
  CHECK(p.sel == 1 && p.top == 0);
  CHECK(move_shot({}, v, -1) == ShotPlace{} && move_shot({ShotGroup::All, 0, 29}, v, 1).sel == 29);
  p = move_shot(p, v, 16);  // the fifth row
  CHECK(p.sel == 17 && p.top == 1);
  CHECK(clamp_shots({ShotGroup::All, 99, 99}, v) == (ShotPlace{ShotGroup::All, 4, 29}));
  CHECK(clamp_shots({ShotGroup::Gifs, 99, 99}, v) == (ShotPlace{ShotGroup::Gifs, 0, 14}));
  CHECK(clamp_shots({ShotGroup::Gifs, 9, 9}, {}) == (ShotPlace{ShotGroup::Gifs, 0, 0}));
  // A new one: the same picture stays chosen. The chosen one gone: the next one is.
  std::vector<ClipFile> more = v, fewer = v;
  more.insert(more.begin(), shot(L"javil-new.png"));
  CHECK(keep_shots(p, v, more).sel == 18);
  fewer.erase(fewer.begin() + 17);
  CHECK_EQ(keep_shots(p, v, fewer).sel, 17);
  CHECK_EQ(keep_shots({ShotGroup::All, 4, 29}, v, {v.begin(), v.end() - 1}).sel, 28);
  CHECK(keep_shots(p, v, {}) == ShotPlace{});
  CHECK(keep_shots({}, {}, v) == ShotPlace{});  // the first look: the newest
  CHECK_EQ(keep_shots({ShotGroup::Gifs, 0, 3}, v, more).sel, 3);
}

TEST(shot_size_texts) {
  CHECK(shot_size_text(0) == L"1 KB" && shot_size_text(900) == L"1 KB" && shot_size_text(310'400) == L"310 KB");
  CHECK(shot_size_text(999'600) == L"1.0 MB" && shot_size_text(2'449'000) == L"2.4 MB" && shot_size_text(9'960'000) == L"10 MB");
  CHECK(shot_size_text(31'000'000) == L"31 MB" && shot_size_text(1'250'000'000) == L"1.3 GB");
}

TEST(unique_file_names) {
  auto taken = [](const std::wstring& p) { return p == L"D:\\javil-1.png" || p == L"D:\\javil-1_2.png"; };
  CHECK(unique_file(L"D:\\", L"javil-1.gif", taken) == L"D:\\javil-1.gif");
  CHECK(unique_file(L"D:\\", L"javil-1.png", taken) == L"D:\\javil-1_3.png");
}
