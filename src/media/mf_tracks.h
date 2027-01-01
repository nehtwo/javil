#pragma once
// An MP4's tracks through a Source Reader, which lists them in an order of its own.
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <vector>

namespace javil {

struct MfTrack {
  DWORD index;  // the reader's
  Microsoft::WRL::ComPtr<IMFMediaType> type;
  bool video;
};

// The video and sound tracks in the file's order: video, then the sound tracks, the mix first. The reader lists them in
// REVERSE moov order (the last trak is index 0). That is undocumented, so it is read from where the video sits: last means
// reversed (as seen), first means moov order already. `known` is false for video anywhere else, or none.
inline std::vector<MfTrack> tracks_in_file_order(IMFSourceReader* reader, bool& known) {
  std::vector<MfTrack> v;
  for (DWORD i = 0;; ++i) {
    Microsoft::WRL::ComPtr<IMFMediaType> type;
    if (FAILED(reader->GetNativeMediaType(i, 0, &type))) break;
    GUID major{};
    type->GetMajorType(&major);
    if (major == MFMediaType_Video || major == MFMediaType_Audio) v.push_back({i, type, major == MFMediaType_Video});
  }
  known = !v.empty() && (v.back().video || v.front().video);
  if (known && v.back().video) std::reverse(v.begin(), v.end());
  return v;
}

}  // namespace javil
