#include "core/replay_logic.h"

#include <algorithm>
#include <cwchar>

namespace javil {
namespace {
constexpr uint64_t kAudioBitsPerSecond = 192000;
constexpr size_t kTipChars = 127;  // NOTIFYICONDATA szTip holds 128 with the terminator
}  // namespace

int clamp_replay_minutes(int m) {
  return m >= kReplayMinMinutes && m <= kReplayMaxMinutes ? m : kReplayDefaultMinutes;
}

bool is_replay_preset(int m) { return std::find(std::begin(kReplayPresets), std::end(kReplayPresets), m) != std::end(kReplayPresets); }

uint64_t replay_estimate_bytes(Size out, int fps, Quality q, int minutes) {
  const uint64_t bits = uint64_t(bitrate_for(out, fps, q)) + kAudioBitsPerSecond;
  return bits * 60 * uint64_t(std::max(minutes, 0)) / 8;
}

std::wstring replay_estimate_label(uint64_t bytes) {
  wchar_t buf[48];
  if (bytes >= 1000000000ull) {
    const uint64_t tenths = (bytes + 50000000ull) / 100000000ull;  // half up
    std::swprintf(buf, 48, L"ABOUT %llu.%llu GB ON DISK", (unsigned long long)(tenths / 10),
                  (unsigned long long)(tenths % 10));
  } else {
    std::swprintf(buf, 48, L"ABOUT %llu MB ON DISK", (unsigned long long)((bytes + 500000ull) / 1000000ull));
  }
  return buf;
}

Size replay_estimate_size(ResolutionCap cap, Size primary) { return output_size(primary, cap); }

bool replay_start_space_ok(uint64_t free_bytes, uint64_t estimate) { return free_bytes >= 2 * estimate + 1000000000ull; }

bool replay_save_space_ok(uint64_t free_bytes, uint64_t cut_bytes) {
  return free_bytes >= cut_bytes + 256ull * 1024 * 1024;
}

bool replay_save_space_ok(uint64_t buffer_free, uint64_t save_free, bool same_volume, uint64_t cut_bytes) {
  constexpr uint64_t kMargin = 256ull * 1024 * 1024, kPacerFloor = 200ull * 1024 * 1024;
  const uint64_t buffer_need = cut_bytes + kPacerFloor + kMargin, save_need = cut_bytes + kMargin;
  if (same_volume) return buffer_free >= buffer_need + save_need;
  return buffer_free >= buffer_need && save_free >= save_need;
}

std::wstring replay_tooltip_on(std::wstring_view game) {
  const std::wstring prefix = L"REPLAY ON \u2014 ";
  std::wstring s = prefix;
  s += game;
  if (s.size() <= kTipChars) return s;
  s.resize(kTipChars - 3);
  return s + L"...";
}

}  // namespace javil
