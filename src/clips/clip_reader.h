#pragma once
// Reading a finished MP4 through Media Foundation: what is in it, pictures scaled to where they are shown, and each
// sound track apart. The file is open for reading only and shared with everybody, so it can be renamed, moved or
// deleted meanwhile. For a worker thread with COM; never the tray.
#include <windows.h>

#include <d3d11.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/hotkey.h"
#include "core/resolution.h"
#include "media/mf_tracks.h"

namespace javil {

inline constexpr int kClipRate = 48000;       // every sound track is read as this many stereo float frames a second
inline constexpr int64_t kHns = 10'000'000;  // Media Foundation's time units in a second

struct ClipFrame {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // top-down BGRA, alpha undefined
  int64_t at = 0;   // hns into the clip
  uint64_t id = 0;  // of this picture, never 0 once read
};
struct ClipFacts {
  int64_t ms = 0;
  int w = 0, h = 0, fps = 0;         // 0: no picture
  std::vector<int64_t> moments;      // marked while it was recorded, ms
  std::vector<std::wstring> tracks;  // the name of each sound track; `Track <n>` where the file has none
};

// The graphics card, for decoding and scaling. Empty: the processor does it.
struct ClipDevice {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d;
  Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> manager;
};
HRESULT make_clip_device(ClipDevice& out);

// The largest size with `of`'s shape inside `fit`, both sides even and at least 2.
Size fit_inside(Size of, Size fit);

class ClipSource {
 public:
  // The picture, scaled to fit inside `fit`. On the graphics card when there is one and it can, else on the processor.
  HRESULT open_video(const std::wstring& path, const ClipDevice& device, Size fit);
  // The pictures as they are decoded, NV12 at the clip's own size, for saving. Without a manager on the processor.
  HRESULT open_frames(const std::wstring& path, IMFDXGIDeviceManager* manager);
  HRESULT open_sound(const std::wstring& path);  // MF_E_INVALIDSTREAMNUMBER: no sound track
  size_t sounds() const { return sounds_.size(); }
  bool on_card() const { return on_card_; }
  Size shown() const { return out_; }                       // after open_frames: the picture as it is meant to look
  int64_t length() const { return length_; }              // hns
  int64_t frame_length() const { return frame_length_; }  // hns

  HRESULT seek(int64_t hns);  // to the keyframe at or before it; the caller drops what comes too early
  // The next picture, copied out only when it is still shown at `from` or later; else `got` is false. S_FALSE: the end.
  HRESULT next_picture(int64_t from, ClipFrame& out, int64_t& at, bool& got);
  HRESULT next_frame(Microsoft::WRL::ComPtr<IMFSample>& out, int64_t& at);  // after open_frames; S_FALSE: the end
  HRESULT frame_type(IMFMediaType** out) { return reader_->GetCurrentMediaType(video_, out); }
  // Appends the next piece of sound track `k`; `at` is its first frame's place. S_FALSE: the end.
  HRESULT next_sound(size_t k, std::vector<float>& out, int64_t& at);
  void skip_sound(size_t k) { reader_->SetStreamSelection(sounds_[k], FALSE); }  // no more of it is read

 private:
  HRESULT open(const std::wstring& path, IMFDXGIDeviceManager* manager);
  HRESULT select_video(const GUID& format, const Size* fit);

  Microsoft::WRL::ComPtr<IMFSourceReader> reader_;
  std::vector<MfTrack> tracks_;
  std::vector<DWORD> sounds_;  // the reader's indexes, in the file's order
  DWORD video_ = 0;
  Size out_{};
  int64_t length_ = 0, frame_length_ = kHns / 30;
  bool on_card_ = false;
};

HRESULT read_facts(const std::wstring& path, ClipFacts& out);
// The picture on screen at `at_ms`, or the last one.
HRESULT read_picture(const std::wstring& path, int64_t at_ms, const ClipDevice& device, Size fit, ClipFrame& out);

}  // namespace javil
