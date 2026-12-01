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
bool copy_image(HWND owner, const ShotImage& img);
// The print window, then the image scaled to fit the page. False if cancelled or failed.
bool print_image(HWND owner, const ShotImage& img);
// Windows' share panel with the image as a PNG file. False if it could not open.
bool share_image(HWND owner, const ShotImage& img);
// Google Lens in the default browser, searching by the image: javil writes a small local page holding the image
// (in %TEMP%\javil) that posts it to Lens when the browser opens it. The image is also copied.
bool search_google(HWND owner, const ShotImage& img);

// javil-YYYY-MM-DD-HHMMSS.png for the local time now.
std::wstring shot_file_name();

}  // namespace javil
