#include "shot/gif_clip.h"

#include <compressapi.h>

#include <cstring>

#include "core/gif_logic.h"

namespace javil {

GifClip::~GifClip() {
  if (compressor_) CloseCompressor(COMPRESSOR_HANDLE(compressor_));
  if (decompressor_) CloseDecompressor(DECOMPRESSOR_HANDLE(decompressor_));
}

void GifClip::reset(Size size) {
  std::lock_guard lock(mu_);
  size_ = size;
  blobs_.clear();
  index_.clear();
  last_.clear();
  bytes_ = 0;
}

bool GifClip::add(const std::vector<uint32_t>& px) {
  const size_t n = size_t(size_.w) * size_t(size_.h);
  if (px.size() != n || n == 0) return false;
  std::lock_guard lock(mu_);
  if (int(index_.size()) >= kGifMaxFrames) return false;
  if (!blobs_.empty() && last_.size() == n && std::memcmp(last_.data(), px.data(), n * 4) == 0) {
    index_.push_back(index_.back());
    return true;
  }
  if (!compressor_) {
    COMPRESSOR_HANDLE h = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS, nullptr, &h)) return false;
    compressor_ = h;
  }
  std::vector<uint8_t> out(n * 4 + 4096);
  SIZE_T used = 0;
  if (!Compress(COMPRESSOR_HANDLE(compressor_), px.data(), n * 4, out.data(), out.size(), &used)) return false;
  if (bytes_ + used > kGifMemoryBudget) return false;
  out.resize(used);
  out.shrink_to_fit();
  bytes_ += used;
  blobs_.push_back(std::move(out));
  index_.push_back(int(blobs_.size()) - 1);
  last_ = px;
  return true;
}

int GifClip::count() const {
  std::lock_guard lock(mu_);
  return int(index_.size());
}

bool GifClip::frame(int i, std::vector<uint32_t>& out) const {
  std::lock_guard lock(mu_);
  if (i < 0 || i >= int(index_.size())) return false;
  if (!decompressor_) {
    DECOMPRESSOR_HANDLE h = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS, nullptr, &h)) return false;
    decompressor_ = h;
  }
  const auto& blob = blobs_[size_t(index_[size_t(i)])];
  out.resize(size_t(size_.w) * size_t(size_.h));
  SIZE_T got = 0;
  return Decompress(DECOMPRESSOR_HANDLE(decompressor_), blob.data(), blob.size(), out.data(), out.size() * 4, &got) &&
         got == out.size() * 4;
}

bool GifClip::same(int a, int b) const {
  std::lock_guard lock(mu_);
  if (a < 0 || b < 0 || a >= int(index_.size()) || b >= int(index_.size())) return false;
  return index_[size_t(a)] == index_[size_t(b)];
}

size_t GifClip::bytes() const {
  std::lock_guard lock(mu_);
  return bytes_;
}

}  // namespace javil
