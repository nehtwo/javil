#pragma once
// What the screenshot editor does with the finished image: save it, put it on the clipboard, print it, share it
// through Windows, or hand it to Google image search in the browser.
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace javil {

struct ShotImage {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // top-down BGRA, opaque
};

bool write_png(const ShotImage& img, const std::wstring& path);
// The Save As window, in `folder` with `name` filled in. Empty when cancelled or failed.
std::wstring save_as(HWND owner, const ShotImage& img, const std::wstring& folder, const std::wstring& name);
// As a bitmap and as PNG, so apps that keep transparency or prefer PNG get it.
// `png`: gets that PNG.
bool copy_image(HWND owner, const ShotImage& img, std::vector<uint8_t>* png = nullptr);
// The print window, then the image scaled to fit the page. False if cancelled or failed.
bool print_image(HWND owner, const ShotImage& img);
// Windows' share panel with the image as a PNG file. False if it could not open.
bool share_image(HWND owner, const ShotImage& img);
// Google Lens in the default browser, searching by the image: javil writes a small local page holding the image
// (in %TEMP%\javil) that posts it to Lens when the browser opens it. The image is also copied.
bool search_google(HWND owner, const ShotImage& img);

// The Save As window for a PNG, or a GIF; the chosen path, empty when cancelled.
std::wstring save_dialog(HWND owner, const std::wstring& folder, const std::wstring& name, bool gif);
// Windows' share panel with a file (a PNG also goes as a picture). False if it could not open.
bool share_file(HWND owner, const std::wstring& path, bool gif);
// A path for a GIF in %TEMP%\javil (javil GIFs there over an hour old are deleted first).
std::wstring gif_temp_path();
// The GIF at `path` on the clipboard: as the file, as GIF data, and `still` (the current frame) as a bitmap.
bool copy_gif(HWND owner, const std::wstring& path, const ShotImage& still);
// The file itself on the clipboard, for chat apps, mail and Explorer.
bool copy_file(HWND owner, const std::wstring& path);
// A PNG or GIF file of javil's own on the clipboard, as the editor copies them.
bool copy_shot_file(HWND owner, const std::wstring& path, bool gif);

// Where screenshots and GIFs go: Screenshots under the save folder, made when it is first needed. The save folder itself
// if that fails, or if it is a link, which the SCREENSHOTS page would not follow.
std::wstring shots_folder(const std::wstring& save_dir);
// A new file there with these bytes, for a copied picture that is to be kept. Leaves nothing when it fails.
bool keep_shot(const std::wstring& save_dir, const std::wstring& name, const std::vector<uint8_t>& bytes);
// The same with the file at `path`.
bool keep_shot_file(const std::wstring& save_dir, const std::wstring& name, const std::wstring& path);

// javil-YYYY-MM-DD-HHMMSS.png (and .gif) for the local time now.
std::wstring shot_file_name();
std::wstring gif_file_name();

}  // namespace javil
