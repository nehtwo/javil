#include "shot/shot_output.h"

#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <shobjidl_core.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Storage.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

#include "core/format.h"
#include "core/shot_list.h"
#include "shot/shot_read.h"
#include "ui/gfx.h"

using Microsoft::WRL::ComPtr;
namespace dt = winrt::Windows::ApplicationModel::DataTransfer;

namespace javil {
namespace {

bool encode_png(const ShotImage& img, IStream* stream) {
  IWICImagingFactory* wic = Gfx::wic();
  if (!wic || img.w <= 0 || img.h <= 0) return false;
  ComPtr<IWICBitmap> bmp;
  if (FAILED(wic->CreateBitmapFromMemory(UINT(img.w), UINT(img.h), GUID_WICPixelFormat32bppBGRA, UINT(img.w * 4),
                                          UINT(img.px.size() * 4),
                                          reinterpret_cast<BYTE*>(const_cast<uint32_t*>(img.px.data())), &bmp)))
    return false;
  ComPtr<IWICBitmapEncoder> enc;
  if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc))) return false;
  if (FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache))) return false;
  ComPtr<IWICBitmapFrameEncode> frame;
  if (FAILED(enc->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))) return false;
  if (FAILED(frame->SetSize(UINT(img.w), UINT(img.h)))) return false;
  WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;  // opaque: no alpha channel in the file
  if (FAILED(frame->SetPixelFormat(&fmt))) return false;
  ComPtr<IWICFormatConverter> conv;
  if (FAILED(wic->CreateFormatConverter(&conv))) return false;
  if (FAILED(conv->Initialize(bmp.Get(), fmt, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
    return false;
  if (FAILED(frame->WriteSource(conv.Get(), nullptr)) || FAILED(frame->Commit())) return false;
  return SUCCEEDED(enc->Commit());
}

std::vector<uint8_t> png_bytes(const ShotImage& img) {
  std::vector<uint8_t> out;
  ComPtr<IStream> stream;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !encode_png(img, stream.Get())) return out;
  STATSTG st{};
  stream->Stat(&st, STATFLAG_NONAME);
  out.resize(size_t(st.cbSize.QuadPart));
  LARGE_INTEGER zero{};
  stream->Seek(zero, STREAM_SEEK_SET, nullptr);
  ULONG got = 0;
  stream->Read(out.data(), ULONG(out.size()), &got);
  out.resize(got);
  return out;
}

HGLOBAL global_copy(const void* data, size_t size) {
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, size);
  if (!g) return nullptr;
  if (void* p = GlobalLock(g)) {
    memcpy(p, data, size);
    GlobalUnlock(g);
    return g;
  }
  GlobalFree(g);
  return nullptr;
}

// A bottom-up 32-bpp DIB: what CF_DIB and StretchDIBits take.
std::vector<uint8_t> dib(const ShotImage& img) {
  BITMAPINFOHEADER bh{};
  bh.biSize = sizeof bh;
  bh.biWidth = img.w;
  bh.biHeight = img.h;
  bh.biPlanes = 1;
  bh.biBitCount = 32;
  bh.biCompression = BI_RGB;
  bh.biSizeImage = DWORD(img.w * img.h * 4);
  std::vector<uint8_t> out(sizeof bh + bh.biSizeImage);
  memcpy(out.data(), &bh, sizeof bh);
  uint8_t* rows = out.data() + sizeof bh;
  for (int y = 0; y < img.h; ++y)
    memcpy(rows + size_t(img.h - 1 - y) * size_t(img.w) * 4, img.px.data() + size_t(y) * size_t(img.w),
           size_t(img.w) * 4);
  return out;
}

std::wstring temp_dir() {
  wchar_t tmp[MAX_PATH]{};
  GetTempPathW(MAX_PATH, tmp);
  std::wstring dir = std::wstring(tmp) + L"javil";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

std::wstring temp_png_path() { return temp_dir() + L"\\" + shot_file_name(); }

// Files from earlier searches and shares (each holds a screenshot or a GIF) are deleted after an hour.
void remove_old_files(const std::wstring& dir, const wchar_t* pattern) {
  WIN32_FIND_DATAW fd{};
  HANDLE h = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  FILETIME now_ft{};
  GetSystemTimeAsFileTime(&now_ft);
  const ULONGLONG now = (ULONGLONG(now_ft.dwHighDateTime) << 32) | now_ft.dwLowDateTime;
  do {
    const ULONGLONG t = (ULONGLONG(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
    if (now > t && now - t > 36000000000ULL) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());  // 1 hour in 100 ns
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

}  // namespace

std::wstring gif_file_name() {
  std::wstring n = shot_file_name();
  return n.substr(0, n.size() - 3) + L"gif";
}

std::wstring shot_file_name() {
  SYSTEMTIME t{};
  GetLocalTime(&t);
  wchar_t name[64];
  swprintf_s(name, L"javil-%04u-%02u-%02u-%02u%02u%02u.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond);
  return name;
}

bool write_png(const ShotImage& img, const std::wstring& path) {
  ComPtr<IStream> stream;
  if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_DENY_WRITE,
                                    FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream)))
    return false;
  return encode_png(img, stream.Get()) && SUCCEEDED(stream->Commit(STGC_DEFAULT));
}

std::wstring save_as(HWND owner, const ShotImage& img, const std::wstring& folder, const std::wstring& name) {
  const std::wstring out = save_dialog(owner, folder, name, false);
  return !out.empty() && write_png(img, out) ? out : std::wstring();
}

std::wstring save_dialog(HWND owner, const std::wstring& folder, const std::wstring& name, bool gif) {
  ComPtr<IFileSaveDialog> dlg;
  if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return {};
  const COMDLG_FILTERSPEC types[] = {gif ? COMDLG_FILTERSPEC{L"GIF animation", L"*.gif"}
                                        : COMDLG_FILTERSPEC{L"PNG image", L"*.png"}};
  dlg->SetFileTypes(1, types);
  dlg->SetDefaultExtension(gif ? L"gif" : L"png");
  dlg->SetFileName(name.c_str());
  dlg->SetTitle(gif ? L"Save GIF" : L"Save screenshot");
  ComPtr<IShellItem> dir;
  if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&dir))))
    dlg->SetFolder(dir.Get());
  if (FAILED(dlg->Show(owner))) return {};
  ComPtr<IShellItem> item;
  if (FAILED(dlg->GetResult(&item))) return {};
  PWSTR path = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
  std::wstring out(path);
  CoTaskMemFree(path);
  return out;
}

// A bitmap on the clipboard, and the same as PNG.
static bool set_picture(HWND owner, const std::vector<uint8_t>& d, const std::vector<uint8_t>& png) {
  if (!OpenClipboard(owner)) return false;
  EmptyClipboard();
  bool ok = false;
  if (HGLOBAL g = global_copy(d.data(), d.size())) {
    if (SetClipboardData(CF_DIB, g)) ok = true;
    else GlobalFree(g);
  }
  if (!png.empty()) {
    if (HGLOBAL g = global_copy(png.data(), png.size())) {
      if (!SetClipboardData(RegisterClipboardFormatW(L"PNG"), g)) GlobalFree(g);
    }
  }
  CloseClipboard();
  return ok;
}

bool copy_image(HWND owner, const ShotImage& img, std::vector<uint8_t>* png) {
  std::vector<uint8_t> bytes = png_bytes(img);
  const bool ok = set_picture(owner, dib(img), bytes);
  if (png) *png = std::move(bytes);
  return ok;
}

static std::vector<uint8_t> file_bytes(const std::wstring& path) {
  std::vector<uint8_t> bytes;
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return bytes;
  LARGE_INTEGER size{};
  if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (int64_t(1) << 31)) {
    bytes.resize(size_t(size.QuadPart));
    DWORD got = 0;
    if (!ReadFile(f, bytes.data(), DWORD(bytes.size()), &got, nullptr) || got != bytes.size()) bytes.clear();
  }
  CloseHandle(f);
  return bytes;
}

bool copy_shot_file(HWND owner, const std::wstring& path, bool gif) {
  Size size{};
  ClipFrame f;
  if (FAILED(read_shot(path, {}, size, f))) return false;
  for (uint32_t& p : f.px) p |= 0xFF000000u;
  const ShotImage img{f.w, f.h, std::move(f.px)};
  return gif ? copy_gif(owner, path, img) : set_picture(owner, dib(img), file_bytes(path));
}

std::wstring shots_folder(const std::wstring& save_dir) {
  const std::wstring dir = shots_dir(save_dir);
  SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  const DWORD is = GetFileAttributesW(dir.c_str());
  const bool own = is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY) && !(is & FILE_ATTRIBUTE_REPARSE_POINT);
  return own ? dir : save_dir;
}

bool keep_shot_file(const std::wstring& save_dir, const std::wstring& name, const std::wstring& path) {
  return keep_shot(save_dir, name, file_bytes(path));
}

bool keep_shot(const std::wstring& save_dir, const std::wstring& name, const std::vector<uint8_t>& bytes) {
  if (bytes.empty()) return false;
  const std::wstring path = unique_file(shots_folder(save_dir), name, [](const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
  });
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  const bool ok = WriteFile(f, bytes.data(), DWORD(bytes.size()), &n, nullptr) && n == bytes.size();
  CloseHandle(f);
  if (!ok) DeleteFileW(path.c_str());
  return ok;
}

bool print_image(HWND owner, const ShotImage& img) {
  PRINTDLGW pd{};
  pd.lStructSize = sizeof pd;
  pd.hwndOwner = owner;
  pd.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
  if (!PrintDlgW(&pd) || !pd.hDC) return false;
  HDC dc = pd.hDC;
  DOCINFOW di{};
  di.cbSize = sizeof di;
  di.lpszDocName = L"javil screenshot";
  bool ok = false;
  if (StartDocW(dc, &di) > 0 && StartPage(dc) > 0) {
    // As large as fits the printable area, centred, keeping the aspect ratio.
    const int pw = GetDeviceCaps(dc, HORZRES), ph = GetDeviceCaps(dc, VERTRES);
    const double k = std::min(double(pw) / img.w, double(ph) / img.h);
    const int w = int(img.w * k), h = int(img.h * k);
    const std::vector<uint8_t> d = dib(img);
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    ok = StretchDIBits(dc, (pw - w) / 2, (ph - h) / 2, w, h, 0, 0, img.w, img.h, d.data() + sizeof(BITMAPINFOHEADER),
                       reinterpret_cast<const BITMAPINFO*>(d.data()), DIB_RGB_COLORS, SRCCOPY) != GDI_ERROR;
    EndPage(dc);
    EndDoc(dc);
  }
  DeleteDC(dc);
  if (pd.hDevMode) GlobalFree(pd.hDevMode);
  if (pd.hDevNames) GlobalFree(pd.hDevNames);
  return ok;
}

bool share_image(HWND owner, const ShotImage& img) {
  const std::wstring path = temp_png_path();
  return write_png(img, path) && share_file(owner, path, false);
}

std::wstring gif_temp_path() {
  const std::wstring dir = temp_dir();
  remove_old_files(dir, L"javil-*.gif");
  return dir + L"\\" + gif_file_name();
}

// On the open clipboard.
static bool set_file(const std::wstring& path) {
  std::vector<uint8_t> drop(sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t), 0);
  auto* df = reinterpret_cast<DROPFILES*>(drop.data());
  df->pFiles = sizeof(DROPFILES);
  df->fWide = TRUE;
  std::memcpy(drop.data() + sizeof(DROPFILES), path.c_str(), path.size() * sizeof(wchar_t));
  if (HGLOBAL g = global_copy(drop.data(), drop.size())) {
    if (SetClipboardData(CF_HDROP, g)) return true;
    GlobalFree(g);
  }
  return false;
}

bool copy_file(HWND owner, const std::wstring& path) {
  bool open = false;
  for (int i = 0; i < 10 && !(open = OpenClipboard(owner) != FALSE); ++i) Sleep(20);  // another program may be at it
  if (!open) return false;
  EmptyClipboard();
  const bool ok = set_file(path);
  CloseClipboard();
  return ok;
}

bool copy_gif(HWND owner, const std::wstring& path, const ShotImage& still) {
  const std::vector<uint8_t> bytes = file_bytes(path);
  if (bytes.empty() || !OpenClipboard(owner)) return false;
  EmptyClipboard();
  // The file itself (chat apps, mail and Explorer take it as an animated GIF)...
  bool ok = set_file(path);
  // ...its bytes for apps that read GIF data, and the current frame for apps that only take a picture.
  if (HGLOBAL g = global_copy(bytes.data(), bytes.size())) {
    if (!SetClipboardData(RegisterClipboardFormatW(L"GIF"), g)) GlobalFree(g);
  }
  const std::vector<uint8_t> d = dib(still);
  if (!d.empty()) {
    if (HGLOBAL g = global_copy(d.data(), d.size())) {
      if (!SetClipboardData(CF_DIB, g)) GlobalFree(g);
    }
  }
  CloseClipboard();
  return ok;
}

bool share_file(HWND owner, const std::wstring& path, bool gif) {
  try {
    auto interop = winrt::get_activation_factory<dt::DataTransferManager, IDataTransferManagerInterop>();
    dt::DataTransferManager dtm{nullptr};
    winrt::check_hresult(interop->GetForWindow(owner, winrt::guid_of<dt::DataTransferManager>(), winrt::put_abi(dtm)));
    // The handler stays registered for the editor's life: one share at a time, always the latest file.
    static winrt::event_token token{};
    static dt::DataTransferManager registered{nullptr};
    if (registered) registered.DataRequested(token);
    registered = dtm;
    token = dtm.DataRequested(
        [path, gif](dt::DataTransferManager const&, dt::DataRequestedEventArgs args) -> winrt::fire_and_forget {
          auto request = args.Request();
          auto deferral = request.GetDeferral();
          try {
            auto file = co_await winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(path);
            request.Data().Properties().Title(gif ? L"javil GIF" : L"javil screenshot");
            request.Data().SetStorageItems(
                winrt::single_threaded_vector<winrt::Windows::Storage::IStorageItem>({file}));
            if (!gif)
              request.Data().SetBitmap(
                  winrt::Windows::Storage::Streams::RandomAccessStreamReference::CreateFromFile(file));
          } catch (...) {
            request.FailWithDisplayText(gif ? L"javil couldn't prepare the GIF."
                                            : L"javil couldn't prepare the screenshot.");
          }
          deferral.Complete();
        });
    winrt::check_hresult(interop->ShowShareUIForWindow(owner));
    return true;
  } catch (...) {
    return false;
  }
}

bool search_google(HWND owner, const ShotImage& img) {
  copy_image(owner, img);  // handy to have, but Lens gets the image from the page below
  const std::vector<uint8_t> png = png_bytes(img);
  if (png.empty()) return false;
  // Google's search box does not take a pasted image, so the browser posts it to Lens: a local page holding the
  // image as base64 fills a file field and submits it. javil itself sends nothing; the browser does.
  std::string html =
      "<!doctype html><meta charset=\"utf-8\"><title>javil: searching with Google Lens</title>"
      "<body style=\"background:#000;color:#fff;font:14px monospace;padding:24px\">Opening Google Lens...</body>"
      "<form id=\"f\" method=\"post\" enctype=\"multipart/form-data\" action=\"https://lens.google.com/v3/upload\">"
      "<input type=\"file\" name=\"encoded_image\" id=\"i\"></form><script>var b=\"";
  html += base64_encode(png);
  html +=
      "\";var d=atob(b),u=new Uint8Array(d.length);for(var k=0;k<d.length;k++)u[k]=d.charCodeAt(k);"
      "var t=new DataTransfer();t.items.add(new File([u],\"javil.png\",{type:\"image/png\"}));"
      "document.getElementById(\"i\").files=t.files;document.getElementById(\"f\").submit();</script>";
  const std::wstring dir = temp_dir();
  remove_old_files(dir, L"javil-lens-*.html");
  const std::wstring path = dir + L"\\javil-lens-" + shot_file_name().substr(6, 17) + L".html";  // date-time
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const bool ok = WriteFile(f, html.data(), DWORD(html.size()), &written, nullptr) && written == html.size();
  CloseHandle(f);
  if (!ok) return false;
  return reinterpret_cast<INT_PTR>(ShellExecuteW(owner, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

}  // namespace javil
