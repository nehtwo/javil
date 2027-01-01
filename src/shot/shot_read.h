#pragma once
// Reads javil's screenshots and GIFs back for the SCREENSHOTS page. Files are opened for sharing, so they can be deleted or
// moved meanwhile. Needs COM on the calling thread.
#include <windows.h>

#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "clips/clip_reader.h"
#include "core/resolution.h"

namespace javil {

// Larger ones are refused, whatever they hold.
inline constexpr uint64_t kShotMostPixels = 128'000'000, kGifMostPixels = 8'500'000, kShotMostBytes = 512'000'000;

// A picture, or a GIF's first one, made smaller where it does not fit inside `fit` ({}: as it is). `size`: its own.
HRESULT read_shot(const std::wstring& path, Size fit, Size& size, ClipFrame& out);

// A GIF's pictures, one after the other and round again.
class GifFrames {
 public:
  GifFrames() = default;
  ~GifFrames();
  GifFrames(const GifFrames&) = delete;
  GifFrames& operator=(const GifFrames&) = delete;

  HRESULT open(const std::wstring& path);
  Size size() const { return size_; }
  int count() const { return count_; }
  HRESULT next(ClipFrame& out, int& ms);  // `ms`: how long it shows

 private:
  HANDLE file_ = INVALID_HANDLE_VALUE;
  Microsoft::WRL::ComPtr<IWICImagingFactory> wic_;
  Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder_;
  Size size_{};
  int count_ = 0, at_ = 0, disposal_ = 0;
  RectI drawn_{};
  std::vector<uint32_t> canvas_, before_;
};

}  // namespace javil
