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

uint64_t replay_estimate_bytes(int bitrate_mbps, int minutes) {
  const uint64_t bits = uint64_t(std::max(bitrate_mbps, 0)) * 1'000'000ull + kAudioBitsPerSecond;
  return bits * 60 * uint64_t(std::max(minutes, 0)) / 8;
}

std::wstring replay_estimate_label(uint64_t bytes) {
  wchar_t buf[48];
  const uint64_t mb = (bytes + 500000ull) / 1000000ull;  // round to MB first, so 999.6 MB is not shown as 1000 MB
  if (mb >= 1000) {
    const uint64_t tenths = (bytes + 50000000ull) / 100000000ull;  // half up
    std::swprintf(buf, 48, L"ABOUT %llu.%llu GB ON DISK", (unsigned long long)(tenths / 10),
                  (unsigned long long)(tenths % 10));
  } else {
    std::swprintf(buf, 48, L"ABOUT %llu MB ON DISK", (unsigned long long)mb);
  }
  return buf;
}

bool replay_start_space_ok(uint64_t free_bytes, uint64_t estimate) { return free_bytes >= 2 * estimate + 1000000000ull; }

bool replay_save_space_ok(uint64_t buffer_free, uint64_t save_free, bool same_volume, uint64_t cut_bytes) {
  constexpr uint64_t kMargin = 256ull * 1024 * 1024, kPacerFloor = 200ull * 1024 * 1024;
  const uint64_t buffer_need = cut_bytes + kPacerFloor + kMargin, save_need = cut_bytes + kMargin;
  if (same_volume) return buffer_free >= buffer_need + save_need;
  return buffer_free >= buffer_need && save_free >= save_need;
}

namespace {
// prefix + game, cut with "..." to fit the tray tooltip without splitting a surrogate pair.
std::wstring fit_tip(const std::wstring& prefix, std::wstring_view game) {
  std::wstring s = prefix;
  s += game;
  if (s.size() <= kTipChars) return s;
  size_t n = kTipChars - 3;
  if (n > 0 && s[n - 1] >= 0xD800 && s[n - 1] <= 0xDBFF) --n;  // a lead surrogate with its trail cut off
  s.resize(n);
  return s + L"...";
}
}  // namespace

Settings replay_sound_settings(const Settings& s, bool desktop) {
  Settings out = s;
  out.app_sound = !desktop;
  out.app_exes = desktop ? std::vector<std::wstring>{} : std::vector<std::wstring>{kRecordedWindowApp};
  out.system_sound = desktop;
  out.mic = s.replay_mic;
  return out;
}

int replay_wait_slot(uint32_t signalled, bool has_game) {
  const uint32_t first = has_game ? 0 : 1, count = uint32_t(kReplayWaitSlots) - first;
  if (signalled < count) return int(signalled + first);
  if (signalled == count) return kReplayWaitMessage;
  return -1;
}

std::optional<ReplayArg> parse_replay_arg(std::wstring_view arg) {
  if (arg == L"desktop") return ReplayArg{true, 0};
  if (arg.empty() || arg.size() > 10) return std::nullopt;
  uint64_t v = 0;
  for (wchar_t c : arg) {
    if (c < L'0' || c > L'9') return std::nullopt;
    v = v * 10 + uint64_t(c - L'0');
  }
  if (v == 0 || v > 0xFFFFFFFFull) return std::nullopt;
  return ReplayArg{false, uint32_t(v)};
}

std::wstring replay_tooltip_on(std::wstring_view game) { return fit_tip(L"REPLAY ON \u2014 ", game); }

std::wstring replay_tooltip_desktop() { return L"INSTANT REPLAY: DESKTOP"; }

std::wstring replay_tooltip_cant_capture(std::wstring_view game) { return fit_tip(L"REPLAY CAN'T CAPTURE ", game); }

}  // namespace javil
