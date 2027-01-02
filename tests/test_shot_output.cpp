#include <windows.h>

#include <shlobj_core.h>

#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "core/shot_list.h"
#include "made_files.h"
#include "made_pictures.h"
#include "shot/shot_output.h"

using namespace javil;
using namespace javil_test;

namespace {

// Runs `f` with a clipboard of its own, so the one of whoever runs the tests stays as it is.
bool with_own_clipboard(const std::function<void(HWND)>& f) {
  const HWINSTA was = GetProcessWindowStation(), own = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
  if (!own || !SetProcessWindowStation(own)) return false;
  bool ran = false;
  std::thread([&] {
    const HDESK desk = CreateDesktopW(L"made", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) return;
    const HWND w = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    if (GetProcessWindowStation() == own && w) {
      ran = true;
      f(w);
    }
    DestroyWindow(w);
  }).join();
  SetProcessWindowStation(was);
  CloseWindowStation(own);
  return ran;
}
std::vector<uint8_t> copied(UINT format) {
  std::vector<uint8_t> v;
  if (!OpenClipboard(nullptr)) return v;
  if (HANDLE h = GetClipboardData(format)) {
    const auto* p = static_cast<const uint8_t*>(GlobalLock(h));
    v.assign(p, p + GlobalSize(h));
    GlobalUnlock(h);
  }
  CloseClipboard();
  return v;
}
bool starts(const std::vector<uint8_t>& v, const std::vector<uint8_t>& with) {
  return !with.empty() && v.size() >= with.size() && std::equal(with.begin(), with.end(), v.begin());
}

}  // namespace

TEST(copy_shot_files) {
  Com com;
  javil_test::Folder f(L"shot_copy");
  const std::wstring still = f.dir + L"\\javil-a.png", moving = f.dir + L"\\javil-a.gif", bad = f.dir + L"\\javil-b.png";
  png(still, 30, 20);
  write(moving, kGif);
  write(bad, std::vector<uint8_t>(500, 7));
  CHECK(with_own_clipboard([&](HWND w) {
    CHECK(copy_shot_file(w, still, false));
    CHECK(starts(copied(RegisterClipboardFormatW(L"PNG")), bytes_of(still)));  // the file's own, whole
    const std::vector<uint8_t> dib = copied(CF_DIB);
    CHECK(dib.size() >= sizeof(BITMAPINFOHEADER));
    if (dib.size() >= sizeof(BITMAPINFOHEADER)) {
      const auto* h = reinterpret_cast<const BITMAPINFOHEADER*>(dib.data());
      CHECK(h->biWidth == 30 && std::abs(h->biHeight) == 20);
    }
    CHECK(!copy_shot_file(w, bad, false) && !copy_shot_file(w, f.dir + L"\\none.png", false));
    CHECK(!copied(CF_DIB).empty());  // what was there stays
    CHECK(copy_shot_file(w, moving, true));
    CHECK(starts(copied(RegisterClipboardFormatW(L"GIF")), kGif) && !copied(CF_HDROP).empty() && !copied(CF_DIB).empty());
  }));
}

TEST(keep_copied_shot) {
  javil_test::Folder f(L"shot_keep");
  const std::vector<uint8_t> bytes{1, 2, 3};
  const std::wstring in = shots_dir(f.dir);
  CHECK(keep_shot(f.dir, L"javil-a.png", bytes) && keep_shot(f.dir, L"javil-a.png", bytes));  // two in one second
  CHECK(bytes_of(in + L"\\javil-a.png") == bytes && bytes_of(in + L"\\javil-a_2.png") == bytes);
  CHECK(!keep_shot(f.dir, L"javil-b.png", {}));
  CHECK(keep_shot_file(f.dir, L"javil-c.gif", in + L"\\javil-a.png") && bytes_of(in + L"\\javil-c.gif") == bytes);
  CHECK(!keep_shot_file(f.dir, L"javil-d.gif", in + L"\\none.gif"));
  CHECK(GetFileAttributesW((in + L"\\javil-d.gif").c_str()) == INVALID_FILE_ATTRIBUTES);
  CHECK(!keep_shot(f.dir, L"no:such/name.png", bytes));
}

TEST(shots_folder_falls_back) {
  javil_test::Folder f(L"shot_folder"), g(L"shot_folder2"), away(L"shot_folder3");
  CHECK(shots_folder(f.dir + L"\\new") == shots_dir(f.dir + L"\\new"));  // both made
  put(shots_dir(f.dir));                                                // a file has the name
  CHECK(shots_folder(f.dir) == f.dir);
  CHECK_EQ(_wsystem((L"mklink /J \"" + shots_dir(g.dir) + L"\" \"" + away.dir + L"\" >nul").c_str()), 0);
  CHECK(shots_folder(g.dir) == g.dir);
}

TEST(copy_file_puts_the_file_on_the_clipboard) {
  const std::wstring path = L"C:\\clips\\Caf\u00e9 one.mp4";
  CHECK(with_own_clipboard([&](HWND w) {
    CHECK(copy_file(w, path));
    const std::vector<uint8_t> drop = copied(CF_HDROP);
    const DROPFILES* head = reinterpret_cast<const DROPFILES*>(drop.data());
    CHECK(drop.size() >= sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t));  // ends in an empty name
    if (drop.size() < sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t)) return;
    CHECK(head->fWide && path == reinterpret_cast<const wchar_t*>(drop.data() + head->pFiles));
  }));
}
