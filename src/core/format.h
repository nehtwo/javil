#pragma once
#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace javil {

// A separator between them, unless `dir` ends in one, as D:\ does.
std::wstring join_path(const std::wstring& dir, const std::wstring& name);

// `name`, with _2, _3 and so on before its three-letter ending while the file exists.
std::wstring unique_file(const std::wstring& dir, const std::wstring& name,
                         const std::function<bool(const std::wstring&)>& exists);
std::wstring clip_filename(const SYSTEMTIME& t);
std::wstring unique_clip_path(const std::wstring& dir, const SYSTEMTIME& t,
                              const std::function<bool(const std::wstring&)>& exists);
// Instant replay clips: "javil_<date>_<time> replay.mp4", bumped like unique_clip_path.
std::wstring replay_clip_filename(const SYSTEMTIME& t);
std::wstring unique_replay_clip_path(const std::wstring& dir, const SYSTEMTIME& t,
                                     const std::function<bool(const std::wstring&)>& exists);

std::wstring format_duration(int64_t ms);
std::wstring format_size(uint64_t bytes);

// `s` in lines of at most `cols` characters, broken at spaces; a longer word is cut. At least one character a line.
std::vector<std::wstring> wrap_words(const std::wstring& s, size_t cols);

enum Warning : uint32_t {
  MicBlocked = 1,
  AppNotRunning = 2,
  StepDown = 4,
  Hdr = 8,
  DiskFull = 16,
  WindowClosed = 32,
  MonitorLost = 64,
  SaveDirFallback = 128,
  AudioFailed = 256,
  // Not a balloon line: the recorder failed before anything usable was saved (the tray shows RECORDING FAILED).
  RecorderFailed = 512,
  MediaMissing = 1024,  // N editions without the Media Feature Pack: no mfplat.dll
  WriteFailed = 2048,   // a frame or sound write failed for a reason other than a full disk
  GpuFailed = 4096,     // no D3D11 device, or Windows.Graphics.Capture refused the target
  SaveFailed = 8192,    // neither the save folder nor the default folder can be written
  CameraBlocked = 16384,  // Windows privacy blocks the camera: recorded without the overlay
  CameraFailed = 32768,   // no camera, or it could not start: recorded without the overlay
  MicFallback = 65536,    // the chosen microphone was not found: the default one was used
  DrawingFailed = 131072,  // the marks layer failed: recorded without the drawing from then on
  NothingBuffered = 262144,  // instant replay: a save before anything was buffered (the tray says NO REPLAY RUNNING)
};

struct SavedInfo {
  std::wstring path;
  int64_t duration_ms;
  uint64_t bytes;
  uint32_t warnings;
  int out_w, out_h, fps;
};

std::wstring saved_title();
std::wstring saved_body(const SavedInfo& info);
std::wstring failed_title();
// The cause lines for a failed result's warnings (DiskFull, WindowClosed, MonitorLost and the four start and write
// failures); `Recorder stopped unexpectedly. Try again.` when none is set (a crash sends no result: 0).
std::wstring failed_body(uint32_t warnings);
// For javil.log: "hr=0x887A0004, warnings=0x1000: <warning text>; <warning text>". No "hr=" part when hr is 0, and
// RecorderFailed is never listed.
std::wstring failure_detail(long hr, uint32_t warnings);
// A notification body fits szInfo (255 characters): whole first lines are kept, then `...`.
std::wstring clamp_balloon_body(const std::wstring& body, size_t max_chars = 255);

struct SaveDirChoice {
  std::wstring dir;
  bool fell_back;  // the configured folder failed; `dir` is the default folder
  bool usable;     // `dir` can be written (false: SaveFailed)
};
SaveDirChoice choose_save_dir(const std::wstring& configured, const std::wstring& default_dir,
                              const std::function<bool(const std::wstring&)>& ensure_dir);

std::wstring default_save_dir();       // FOLDERID_Videos + \javil
bool ensure_dir(const std::wstring&);  // creates nested folders, verifies a temp file can be written

// A game's name as the name of its clip folder: what Windows forbids is removed, at most 64 characters. Empty when
// nothing usable is left.
std::wstring game_folder_name(std::wstring_view display_name);
// The folder a clip goes in: `base\folder`, or `base` when `folder` is empty, cannot be made or written, or would leave
// no room for a clip's name below MAX_PATH. `made`: the folder is new; only then may it be removed again if no clip
// gets into it.
std::wstring clip_dir(const std::wstring& base, const std::wstring& folder,
                      const std::function<bool(const std::wstring&)>& ensure, bool* made = nullptr);

// Standard base64 with padding (the screenshot editor embeds a PNG in a page for Google Lens).
std::string base64_encode(const std::vector<uint8_t>& in);

}  // namespace javil
