#include "core/clip_edit.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <string_view>

#include "core/session_files.h"

namespace javil {
namespace {

constexpr double kGoodBits = 0.05;  // for each pixel of each picture
constexpr int64_t kLeastVideoBps = 200'000;
constexpr uint64_t kLeastCustom = 5'000'000;

int even(int v) { return v / 2 * 2; }
int even_near(double v) { return int(std::lround(v / 2)) * 2; }
Size even(Size s) { return {even(s.w), even(s.h)}; }

double shape_of(CropShape s) {
  switch (s) {
    case CropShape::Wide: return 16.0 / 9;
    case CropShape::Tall: return 9.0 / 16;
    case CropShape::Square: return 1;
    case CropShape::Classic: return 4.0 / 3;
    default: return 0;
  }
}

// The largest w x h of `shape` inside `room`.
Size largest(double shape, Size room) {
  if (room.w <= room.h * shape) return {room.w, std::min(room.h, even_near(room.w / shape))};
  return {std::min(room.w, even_near(room.h * shape)), room.h};
}

uint64_t bytes_of(int64_t bps, int64_t ms) { return uint64_t(bps) * uint64_t(ms) / 8000; }
int64_t bps_of(uint64_t bytes, int64_t ms) { return int64_t(bytes * 8000 / uint64_t(std::max<int64_t>(ms, 1))); }

// The picture a bitrate is enough for: the first good one of these.
void choose_picture(SaveTarget& t, Size part, int fps) {
  struct Step {
    int lines, fps;
  };
  const int slow = std::min(fps, 30);
  const Step steps[] = {{part.h, fps}, {1440, fps}, {1080, fps}, {720, fps}, {720, slow}, {480, slow}};
  for (const Step& s : steps) {
    if (s.lines > part.h) continue;
    t.size = s.lines == part.h ? part : Size{std::max(2, even_near(double(part.w) * s.lines / part.h)), s.lines};
    t.fps = s.fps;
    if (double(t.video_bps) >= kGoodBits * t.size.w * t.size.h * t.fps) return;
  }
  if (fps > 30 && t.fps > 30) t.fps = 30;  // less than 480 lines to begin with
  t.poor = double(t.video_bps) < kGoodBits * t.size.w * t.size.h * t.fps;
}

int64_t original_bps(const ClipShape& c, Size part) {
  const int64_t video = std::max(bps_of(c.bytes, c.ms) - int64_t(c.tracks) * kSoundBps, kLeastVideoBps);
  const double share = double(part.w) * part.h / std::max(1.0, double(c.size.w) * c.size.h);
  return std::max(int64_t(double(video) * std::min(share, 1.0)), kLeastVideoBps);
}

}  // namespace

ClipTrim move_start(ClipTrim t, int64_t ms, int64_t length) {
  t.to = std::clamp<int64_t>(t.to, 0, length);
  t.from = std::clamp<int64_t>(ms, 0, std::max<int64_t>(t.to - kMinTrimMs, 0));
  return t;
}

ClipTrim move_end(ClipTrim t, int64_t ms, int64_t length) {
  t.to = std::clamp(ms, std::min(t.from + kMinTrimMs, length), length);
  return t;
}

RectI crop_start(CropShape s, Size clip) {
  const Size c = even(clip);
  Size r = c;
  if (const double shape = shape_of(s); shape > 0) {
    r = largest(shape, c);
  } else if (s == CropShape::Free) {
    auto side = [](int v) { return std::max(even_near(v * 0.8), std::min(kMinCrop, v)); };
    r = {side(c.w), side(c.h)};
  }
  const int l = even((c.w - r.w) / 2), t = even((c.h - r.h) / 2);
  return {l, t, l + r.w, t + r.h};
}

RectI crop_move(RectI r, int dx, int dy, Size clip) {
  const Size c = even(clip);
  const int l = even(std::clamp(r.l + dx, 0, c.w - r.w())), t = even(std::clamp(r.t + dy, 0, c.h - r.h()));
  return {l, t, l + r.w(), t + r.h()};
}

RectI crop_corner(RectI r, int corner, int x, int y, CropShape s, Size clip) {
  const Size c = even(clip);
  const bool right = corner % 2 != 0, bottom = corner / 2 != 0;
  const int ax = right ? r.l : r.r, ay = bottom ? r.t : r.b;  // what stays
  const Size room{right ? c.w - ax : ax, bottom ? c.h - ay : ay};
  const int w = right ? x - ax : ax - x, h = bottom ? y - ay : ay - y;
  Size to{std::clamp(even(w), std::min(kMinCrop, room.w), room.w), std::clamp(even(h), std::min(kMinCrop, room.h), room.h)};
  if (const double shape = shape_of(s); shape > 0) {
    const int least = even_near(kMinCrop * std::max(1.0, shape) + 1);  // 128 on the shorter side
    const Size most = largest(shape, room);
    to.w = std::clamp(even_near(std::max(double(w), h * shape)), std::min(least, most.w), most.w);
    to.h = to.w == most.w ? most.h : std::min(room.h, even_near(to.w / shape));
  }
  const int l = right ? ax : ax - to.w, t = bottom ? ay : ay - to.h;
  return {l, t, l + to.w, t + to.h};
}

SizeRange custom_range(const ClipShape& clip, Size part, int64_t ms, int tracks) {
  const int64_t sound = int64_t(tracks) * kSoundBps;
  const uint64_t hi = bytes_of(original_bps(clip, part) + sound, ms);
  return {std::min(hi, std::max(kLeastCustom, bytes_of(sound + kLeastVideoBps, ms))), hi};
}

SaveTarget save_target(SaveSize s, uint64_t custom_bytes, const ClipShape& clip, Size part, int64_t ms, int tracks) {
  part = even(part);
  SaveTarget t{part, clip.fps};
  const int64_t original = original_bps(clip, part);
  t.sound_bps = s == SaveSize::Share ? kShareSoundBps : kSoundBps;
  const int64_t sound = int64_t(tracks) * t.sound_bps;
  t.video_bps = original;
  t.bytes = bytes_of(original + sound, ms);
  if (s == SaveSize::Original) return t;
  uint64_t want = kShareAim;
  if (s == SaveSize::Custom) {
    const SizeRange r = custom_range(clip, part, ms, tracks);
    want = std::clamp(custom_bytes, r.lo, r.hi);
  }
  if (want >= t.bytes) return t;  // it fits as it is
  t.video_bps = bps_of(want, ms) - sound;
  t.bytes = want;
  t.refused = s == SaveSize::Share && t.video_bps < kLeastVideoBps;
  t.video_bps = std::max(t.video_bps, kLeastVideoBps);
  choose_picture(t, part, clip.fps);
  return t;
}

std::optional<SaveTarget> save_again(SaveTarget t, uint64_t bytes, uint64_t custom) {
  if (bytes <= (custom ? custom + custom / 20 : kShareLimit)) return std::nullopt;
  t.video_bps = std::max<int64_t>(int64_t(double(t.video_bps) * double(custom ? custom : kShareAim) / double(bytes) * 0.97), 100'000);
  if (t.fps > 30) {
    t.fps = 30;
    return t;
  }
  for (int lines : {1080, 720, 480, 360, 240})
    if (lines < t.size.h) {
      t.size = {std::max(2, even_near(double(t.size.w) * lines / t.size.h)), lines};
      break;
    }
  return t;
}

SoundPlan sound_plan(size_t tracks, const std::vector<bool>& on, bool separate) {
  auto ticked = [&](size_t i) { return i < on.size() && on[i]; };
  SoundPlan p;
  for (size_t i = 1; i < tracks; ++i)
    if (tracks > 2 ? ticked(i) : ticked(0)) p.after.push_back(int(i));
  p.any = tracks > 2 ? !p.after.empty() : tracks > 0 && ticked(0);
  if (!separate) p.after.clear();
  return p;
}

std::wstring edit_name(const std::wstring& path, const std::function<bool(const std::wstring&)>& exists) {
  constexpr std::wstring_view kTag = L" edit";
  const size_t slash = path.find_last_of(L"\\/"), dot = path.find_last_of(L'.');
  std::wstring stem = dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash) ? path.substr(0, dot) : path;
  size_t end = stem.find_last_not_of(L"0123456789");
  if (end != std::wstring::npos && end + 1 < stem.size() && stem[end] == L' ') --end;  // " edit 2"
  else end = stem.size() - 1;
  if (end + 1 >= kTag.size() && std::wstring_view(stem).substr(end + 1 - kTag.size(), kTag.size()) == kTag)
    stem.resize(end + 1 - kTag.size());
  for (int n = 1;; ++n) {
    const std::wstring name = stem + std::wstring(kTag) + (n > 1 ? L" " + std::to_wstring(n) : L"") + L".mp4";
    if (!exists(name)) return name;
  }
}

bool is_edit_part_name(const std::wstring& name) {
  std::wstring n = name;
  for (wchar_t& c : n) c = wchar_t(std::towlower(c));
  const std::wstring tail = std::wstring(L".mp4") + kEditPart;
  if (!n.ends_with(tail)) return false;
  n.resize(n.size() - tail.size());
  const size_t digits = n.find_last_not_of(L"0123456789");
  if (digits != std::wstring::npos && digits + 1 < n.size() && n[digits] == L' ') n.resize(digits);
  constexpr std::wstring_view kTag = L" edit";
  return (n.size() > kTag.size() && n.ends_with(kTag)) || session_start(n + L" session.mp4").has_value();
}

ClipEdits no_edits(const ClipShape& clip) {
  ClipEdits e;
  e.trim = {0, clip.ms};
  e.on.assign(size_t(clip.tracks), true);
  return e;
}

int64_t kept_ms(const ClipEdits& e) { return e.trim.to - e.trim.from; }

Size kept_size(const ClipEdits& e, const ClipShape& clip) {
  return e.shape == CropShape::Off ? clip.size : Size{e.crop.w(), e.crop.h()};
}

bool anything_changed(const ClipEdits& e, const ClipShape& clip) {
  return e.trim != ClipTrim{0, clip.ms} || kept_size(e, clip) != clip.size || e.size != SaveSize::Original ||
         std::find(e.on.begin(), e.on.end(), false) != e.on.end();
}

static int edit_tracks(const ClipEdits& e, bool separate) { return sound_plan(e.on.size(), e.on, separate).count(); }

SizeRange edit_range(const ClipEdits& e, const ClipShape& clip) {
  return custom_range(clip, kept_size(e, clip), kept_ms(e), edit_tracks(e, true));
}

SaveTarget edit_target(const ClipEdits& e, const ClipShape& clip) {
  return save_target(e.size, e.custom, clip, kept_size(e, clip), kept_ms(e), edit_tracks(e, e.size != SaveSize::Share));
}

ExportRequest export_request(const std::wstring& path, const ClipEdits& e, const ClipShape& clip) {
  ExportRequest r{path};
  r.trim = {e.trim.from, e.trim.to < clip.ms ? e.trim.to : 0};
  if (kept_size(e, clip) != clip.size) r.crop = e.crop;
  if (std::find(e.on.begin(), e.on.end(), false) != e.on.end()) r.on = e.on;
  r.size = e.size;
  if (e.size == SaveSize::Custom) {
    const SizeRange range = edit_range(e, clip);
    r.custom_bytes = std::clamp(e.custom, range.lo, range.hi);
  }
  return r;
}

int64_t share_longest_ms(int tracks) {
  const int64_t least = kLeastVideoBps + int64_t(tracks) * kShareSoundBps;
  return int64_t(kShareAim) * 8000 / least / 1000 * 1000;
}

std::wstring save_size_text(uint64_t bytes) {
  wchar_t s[32];
  const double mb = std::max(double(bytes) / 1e6, 0.1);
  if (mb >= 999.5) std::swprintf(s, 32, L"%llu.%llu GB", (bytes + 50'000'000) / 1'000'000'000, (bytes + 50'000'000) / 100'000'000 % 10);
  else std::swprintf(s, 32, mb >= 99.95 ? L"%.0f MB" : L"%.1f MB", mb);
  return s;
}

ExportFailure export_failure(long hr) {
  if (hr == HRESULT_FROM_WIN32(ERROR_DISK_FULL) || hr == HRESULT_FROM_WIN32(ERROR_HANDLE_DISK_FULL)) return ExportFailure::NoSpace;
  if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) return ExportFailure::Gone;
  return ExportFailure::Other;
}

std::wstring export_failed_title() { return L"CLIP NOT SAVED"; }

std::wstring export_failed_body(ExportFailure f) {
  switch (f) {
    case ExportFailure::NoSpace: return L"Not enough disk space for the new clip.";
    case ExportFailure::TooBig: return L"It came out over 20 MB. Trim it shorter and save again.";
    case ExportFailure::Gone: return L"The clip is no longer there.";
    case ExportFailure::NoMedia: return L"Windows' Media Feature Pack is missing.";
    default: return L"The new clip could not be made. Click for javil.log, which says why.";
  }
}

bool export_has_room(uint64_t free, uint64_t bytes) {
  constexpr uint64_t kSpare = 200'000'000;
  return free >= kSpare && free - kSpare >= bytes;
}

std::wstring export_arguments(const ExportRequest& r) {
  auto num = [](auto v) { return std::to_wstring(v); };
  std::wstring s = L"--export \"" + r.clip + L"\"";
  if (r.trim.from) s += L" --from " + num(r.trim.from);
  if (r.trim.to) s += L" --until " + num(r.trim.to);
  if (r.crop.w() > 0) s += L" --crop " + num(r.crop.l) + L"," + num(r.crop.t) + L"," + num(r.crop.r) + L"," + num(r.crop.b);
  if (!r.on.empty()) {
    s += L" --tracks ";
    for (size_t i = 0; i < r.on.size(); ++i) s += std::wstring(i ? L"," : L"") + (r.on[i] ? L"1" : L"0");
  }
  if (r.size == SaveSize::Share) s += L" --size share";
  if (r.size == SaveSize::Custom) s += L" --size custom:" + num(r.custom_bytes);
  return s;
}

std::optional<ExportRequest> parse_export(int argc, const wchar_t* const* argv) {
  // Whole numbers from 0, parted by commas; empty when it is anything else.
  auto numbers = [](const wchar_t* p) {
    std::vector<int64_t> v;
    for (;; ++p) {
      if (*p < L'0' || *p > L'9') return std::vector<int64_t>{};
      wchar_t* end = nullptr;
      v.push_back(std::wcstoll(p, &end, 10));
      p = end;
      if (!*p) return v;
      if (*p != L',') return std::vector<int64_t>{};
    }
  };
  if (argc < 3 || argc % 2 == 0 || std::wstring_view(argv[1]) != L"--export" || !*argv[2]) return std::nullopt;
  ExportRequest r{argv[2]};
  for (int i = 3; i < argc; i += 2) {
    const std::wstring_view name = argv[i], text = argv[i + 1];
    constexpr std::wstring_view kCustom = L"custom:";
    if (name == L"--size") {
      if (text == L"original") r.size = SaveSize::Original;
      else if (text == L"share") r.size = SaveSize::Share;
      else if (const auto v = text.starts_with(kCustom) ? numbers(argv[i + 1] + kCustom.size()) : std::vector<int64_t>{}; v.size() == 1)
        r.size = SaveSize::Custom, r.custom_bytes = uint64_t(v[0]);
      else return std::nullopt;
      continue;
    }
    const std::vector<int64_t> v = numbers(argv[i + 1]);
    if (name == L"--from" && v.size() == 1) {
      r.trim.from = v[0];
    } else if (name == L"--until" && v.size() == 1) {
      r.trim.to = v[0];
    } else if (name == L"--crop" && v.size() == 4) {
      for (int64_t n : v)
        if (n > 1'000'000) return std::nullopt;
      r.crop = {int(v[0]), int(v[1]), int(v[2]), int(v[3])};
      if (r.crop.w() <= 0 || r.crop.h() <= 0) return std::nullopt;
    } else if (name == L"--tracks" && !v.empty()) {
      for (int64_t n : v) {
        if (n > 1) return std::nullopt;
        r.on.push_back(n == 1);
      }
    } else {
      return std::nullopt;
    }
  }
  if (r.trim.to && r.trim.to <= r.trim.from) return std::nullopt;
  return r;
}

}  // namespace javil
