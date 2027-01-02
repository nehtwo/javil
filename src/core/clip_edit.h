#pragma once
// What can be done to a clip before it is saved as a new one: the rules, without any video in it.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/resolution.h"

namespace javil {

// Discord's limit without Nitro, in bytes. The aim leaves room for what the encoder misses by.
inline constexpr uint64_t kShareLimit = 20'000'000, kShareAim = 19'200'000;
inline constexpr int64_t kMinTrimMs = 1000;
inline constexpr int kMinCrop = 128;
inline constexpr int kSoundBps = 192'000, kShareSoundBps = 128'000;  // of one sound track

// The kept part, in ms. A clip shorter than the shortest one is kept whole.
struct ClipTrim {
  int64_t from = 0, to = 0;
  bool operator==(const ClipTrim&) const = default;
};
ClipTrim move_start(ClipTrim t, int64_t ms, int64_t length);
ClipTrim move_end(ClipTrim t, int64_t ms, int64_t length);

enum class CropShape { Off, Wide, Tall, Square, Classic, Free };  // OFF, 16:9, 9:16, 1:1, 4:3, FREE
// Crops have even places and sizes and stay inside the clip.
RectI crop_start(CropShape s, Size clip);  // the largest in the middle; FREE: eight tenths of each side
RectI crop_move(RectI r, int dx, int dy, Size clip);
// A corner (0 top left, 1 top right, 2 bottom left, 3 bottom right) dragged to x, y; the one across from it stays.
RectI crop_corner(RectI r, int corner, int x, int y, CropShape s, Size clip);

enum class SaveSize { Original, Custom, Share };
struct ClipShape {  // of the clip on disk
  Size size;
  int fps = 0;
  int64_t ms = 0;
  uint64_t bytes = 0;
  int tracks = 0;  // sound
};
struct SaveTarget {
  Size size;
  int fps = 0;
  int64_t video_bps = 0;
  int sound_bps = kSoundBps;
  uint64_t bytes = 0;    // expected
  bool poor = false;     // fewer bits than a good picture needs
  bool refused = false;  // too long for the size asked for
};
// `part`: the size of what the crop keeps. `ms`: of what the trim keeps. `tracks`: sound tracks in the new clip.
SaveTarget save_target(SaveSize s, uint64_t custom_bytes, const ClipShape& clip, Size part, int64_t ms, int tracks);
// What CUSTOM can be set to, from 5 MB or what the sound needs to ORIGINAL's size. Equal: nothing to choose.
struct SizeRange {
  uint64_t lo = 0, hi = 0;
};
SizeRange custom_range(const ClipShape& clip, Size part, int64_t ms, int tracks);
// What to try next after UNDER 20 MB, or CUSTOM's `custom` bytes, came out at `bytes`: fewer bits and a smaller picture.
// Nothing when it fits.
std::optional<SaveTarget> save_again(SaveTarget t, uint64_t bytes, uint64_t custom = 0);

// The new clip's sound tracks. `on` is by the clip's tracks, the mix first; up to two tracks are switched by on[0] alone,
// as in track_ticks(). `after`: the clip's tracks that follow the mix as tracks of their own.
struct SoundPlan {
  bool any = false;
  std::vector<int> after;
  int count() const { return any ? 1 + int(after.size()) : 0; }
};
SoundPlan sound_plan(size_t tracks, const std::vector<bool>& on, bool separate);

// `<name> edit.mp4` beside the clip, then ` edit 2`, ` edit 3`... An edited clip's name is not lengthened again.
std::wstring edit_name(const std::wstring& path, const std::function<bool(const std::wstring&)>& exists);
// An unfinished one: `<name> edit.mp4.javil-part` or `<name> edit 2.mp4.javil-part`, in any case, or the same with
// session_clip_name's names.
inline constexpr wchar_t kEditPart[] = L".javil-part";
bool is_edit_part_name(const std::wstring& name);

// What a process that saves a clip is asked to do, as its command line (--export <clip> ...).
struct ExportRequest {
  std::wstring clip;
  ClipTrim trim;             // to 0: the end
  RectI crop{};          // empty: all of it
  std::vector<bool> on;  // empty: every sound track
  SaveSize size = SaveSize::Original;
  uint64_t custom_bytes = 0;
  bool operator==(const ExportRequest&) const = default;
};

// The edits made to an open clip and not saved yet.
struct ClipEdits {
  ClipTrim trim;
  CropShape shape = CropShape::Off;
  RectI crop{};          // unless OFF
  std::vector<bool> on;  // by sound track
  SaveSize size = SaveSize::Original;
  uint64_t custom = 0;   // CUSTOM's bytes, kept while another is chosen
  bool operator==(const ClipEdits&) const = default;
};
ClipEdits no_edits(const ClipShape& clip);
bool anything_changed(const ClipEdits& e, const ClipShape& clip);
int64_t kept_ms(const ClipEdits& e);
Size kept_size(const ClipEdits& e, const ClipShape& clip);
SaveTarget edit_target(const ClipEdits& e, const ClipShape& clip);
SizeRange edit_range(const ClipEdits& e, const ClipShape& clip);  // custom_range
ExportRequest export_request(const std::wstring& path, const ClipEdits& e, const ClipShape& clip);
int64_t share_longest_ms(int tracks);      // UNDER 20 MB takes no more, in whole seconds
std::wstring save_size_text(uint64_t bytes);  // 19.2 MB, 118 MB, 1.3 GB

// Why it was not saved.
enum class ExportFailure : uint32_t { None, NoSpace, TooBig, Gone, NoMedia, Other };
ExportFailure export_failure(long hr);  // of a failed HRESULT
std::wstring export_failed_title();
std::wstring export_failed_body(ExportFailure f);
// Room for the new clip and 200 MB more.
bool export_has_room(uint64_t free, uint64_t bytes);

std::wstring export_arguments(const ExportRequest& r);
std::optional<ExportRequest> parse_export(int argc, const wchar_t* const* argv);

}  // namespace javil
