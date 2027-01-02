#include "core/replay_logic.h"

#include <algorithm>
#include <cstdlib>
#include <cwchar>

#include "core/audio_mix.h"
#include "core/sound_groups.h"

namespace javil {
namespace {
constexpr size_t kTipChars = 127;  // NOTIFYICONDATA szTip holds 128 with the terminator
}  // namespace

int clamp_replay_minutes(int m) {
  return m >= kReplayMinMinutes && m <= kReplayMaxMinutes ? m : kReplayDefaultMinutes;
}

bool is_replay_preset(int m) { return std::find(std::begin(kReplayPresets), std::end(kReplayPresets), m) != std::end(kReplayPresets); }

uint64_t replay_estimate_bytes(int bitrate_mbps, int minutes, int tracks) {
  const uint64_t bits =
      uint64_t(std::max(bitrate_mbps, 0)) * 1'000'000ull + uint64_t(std::max(tracks, 0)) * kTrackBitsPerSecond;
  return bits * 60 * uint64_t(std::max(minutes, 0)) / 8;
}

std::wstring replay_size_text(uint64_t bytes) {
  wchar_t buf[48];
  const uint64_t mb = (bytes + 500000ull) / 1000000ull;  // round to MB first, so 999.6 MB is not shown as 1000 MB
  if (mb >= 1000) {
    const uint64_t tenths = (bytes + 50000000ull) / 100000000ull;  // half up
    std::swprintf(buf, 48, L"%llu.%llu GB", (unsigned long long)(tenths / 10),
                  (unsigned long long)(tenths % 10));
  } else {
    std::swprintf(buf, 48, L"%llu MB", (unsigned long long)mb);
  }
  return buf;
}

std::wstring replay_estimate_label(uint64_t bytes) { return L"ABOUT " + replay_size_text(bytes) + L" ON DISK"; }

bool replay_start_space_ok(uint64_t free_bytes, uint64_t estimate) { return free_bytes >= 2 * estimate + 1000000000ull; }

bool replay_save_space_ok(uint64_t buffer_free, uint64_t save_free, bool same_volume, uint64_t cut_bytes) {
  constexpr uint64_t kMargin = 256ull * 1024 * 1024, kPacerFloor = 200ull * 1024 * 1024;
  const uint64_t buffer_need = cut_bytes + kPacerFloor + kMargin, save_need = cut_bytes + kMargin;
  if (same_volume) return buffer_free >= buffer_need + save_need;
  return buffer_free >= buffer_need && save_free >= save_need;
}

namespace {
constexpr std::wstring_view kWithSession = L" + whole session";

// prefix + game + suffix, the game cut with "..." to fit the tray tooltip without splitting a surrogate pair.
std::wstring fit_tip(const std::wstring& prefix, std::wstring_view game, std::wstring_view suffix = {}) {
  std::wstring s = prefix;
  s += game;
  const size_t room = kTipChars - suffix.size();
  if (s.size() <= room) return s.append(suffix);
  size_t n = room - 3;
  if (n > 0 && s[n - 1] >= 0xD800 && s[n - 1] <= 0xDBFF) --n;  // a lead surrogate with its trail cut off
  s.resize(n);
  return (s + L"...").append(suffix);
}
}  // namespace

Settings replay_sound_settings(const Settings& s, bool desktop) {
  Settings out = s;
  const bool all = desktop || s.separate_tracks;
  out.app_sound = !all;
  out.app_exes = all ? std::vector<std::wstring>{} : std::vector<std::wstring>{kRecordedWindowApp};
  out.system_sound = all;
  out.mic = s.replay_mic;
  return out;
}

int sound_track_count(const Settings& s, bool replay) {
  const Settings a = replay ? replay_sound_settings(s, replay_films_screen(s.replay_mode)) : s;
  if (!a.mic && !a.app_sound && !a.system_sound) return 0;
  return 1 + int(stem_slots(a.separate_tracks, a.mic, a.system_sound, a.app_sound, a.app_exes.size(),
                            uses_sound_groups(a)).size());
}

std::wstring replay_clip_game(ReplayMode mode, const ReplayGame& g, uint64_t clip_ms) {
  switch (mode) {
    case ReplayMode::Games: return g.tracked;
    case ReplayMode::Desktop: return g.on_screen;
    case ReplayMode::Auto: return g.filming || g.ended_ms_ago < clip_ms ? g.tracked : std::wstring();
  }
  return {};
}

int replay_wait_slot(uint32_t signalled, bool has_game) {
  const uint32_t first = has_game ? 0 : 1, count = uint32_t(kReplayWaitSlots) - first;
  if (signalled < count) return int(signalled + first);
  if (signalled == count) return kReplayWaitMessage;
  return -1;
}

std::optional<ReplayArg> parse_replay_arg(std::wstring_view arg) {
  if (arg == L"desktop") return ReplayArg{ReplayMode::Desktop, 0};
  if (arg == L"auto") return ReplayArg{ReplayMode::Auto, 0};
  if (arg.empty() || arg.size() > 10) return std::nullopt;
  uint64_t v = 0;
  for (wchar_t c : arg) {
    if (c < L'0' || c > L'9') return std::nullopt;
    v = v * 10 + uint64_t(c - L'0');
  }
  if (v == 0 || v > 0xFFFFFFFFull) return std::nullopt;
  return ReplayArg{ReplayMode::Games, uint32_t(v)};
}

bool replay_test_flags_ok(const ReplayTestFlags& f) {
  if (f.desktop && f.autom) return false;
  if (f.autom) return !f.monitor && f.pid == f.game_at;
  if (f.game_at || f.desktop_at) return false;
  if (f.desktop) return !f.pid;
  return f.pid && !f.monitor && !f.exclude_pid;
}

std::optional<double> parse_replay_seconds(std::wstring_view s) {
  if (s.empty() || s.size() > 32) return std::nullopt;
  const std::wstring z(s);
  wchar_t* end = nullptr;
  const double v = std::wcstod(z.c_str(), &end);
  if (end != z.c_str() + z.size() || !(v >= 0 && v <= 4 * 3600)) return std::nullopt;
  return v;
}

std::wstring replay_tooltip_on(std::wstring_view game, bool session) {
  return fit_tip(L"REPLAY ON \u2014 ", game, session ? kWithSession : std::wstring_view());
}

std::wstring replay_tooltip_desktop() { return L"INSTANT REPLAY: DESKTOP"; }

std::wstring replay_tooltip_auto(bool game, bool session) {
  if (!game) return L"INSTANT REPLAY: AUTO (DESKTOP)";
  return std::wstring(L"INSTANT REPLAY: AUTO (GAME)").append(session ? kWithSession : std::wstring_view());
}

AutoStep auto_step(AutoTarget& t, std::optional<uint32_t> requested, bool alive, uint64_t window, uint64_t now,
                   bool lost, bool framed) {
  if (requested) {  // a new request replaces the old one and restarts the retry window, refused windows included
    t.requested = *requested;
    t.deadline = now + kAutoRetryMs;
    t.given_up = false;
    t.recheck_at = 0;
    t.refused = 0;
  }
  if (window != 0 && window == t.refused) window = 0;  // a window that sent no frame counts as none for this request
  const auto desktop = [&] {
    if (t.filming == 0) return AutoStep::None;
    t.filming = 0;
    t.window = 0;
    t.missing = false;
    return AutoStep::FilmDesktop;
  };
  const auto film = [&] {
    t.filming = t.requested;
    t.window = window;
    t.filmed_at = now;
    t.framed = false;
    t.missing = false;
    return AutoStep::FilmGame;
  };
  const auto retry_from_now = [&] {
    t.deadline = now + kAutoRetryMs;
    t.given_up = false;
  };
  if (t.requested == 0 || !alive) return desktop();
  if (t.filming == t.requested) {
    t.framed = t.framed || framed;
    if (!t.framed && now - t.filmed_at >= kAutoFirstFrameMs) {  // nothing ever came: this window cannot be captured
      t.refused = t.window;
      t.given_up = true;
      t.recheck_at = now + kAutoRecheckMs;
      return desktop();
    }
    if (!lost && window == 0) {  // gone for a pass or two (a mode switch, a redraw): leave only after a while
      if (!t.missing) {
        t.missing = true;
        t.missing_since = now;
      }
      if (now - t.missing_since < kAutoMissingMs) return AutoStep::None;
    }
    if (lost || window == 0) {  // closed, or missing too long: the desktop, and a fresh retry window
      retry_from_now();
      return desktop();
    }
    t.missing = false;
    return window == t.window ? AutoStep::None : film();  // another window of the game took over: film that one
  }
  if (now > t.deadline) t.given_up = true;
  if (t.given_up && t.filming == 0) {  // only a slow re-check now and then, while the game runs
    if (now < t.recheck_at) return AutoStep::None;
    t.recheck_at = now + kAutoRecheckMs;
  }
  if (window != 0 && !lost) return film();
  // The window is not there: leave a stale game at once, then keep looking for a fresh retry window.
  if (t.filming != 0) retry_from_now();
  return desktop();
}

bool auto_wants_look(const AutoTarget& t, bool new_request, uint64_t now) {
  return new_request || t.filming != 0 || !t.given_up || now >= t.recheck_at;
}

void auto_film_failed(AutoTarget& t) {
  t.filming = 0;
  t.window = 0;
  t.missing = false;
}

std::wstring replay_tooltip_cant_capture(std::wstring_view game) { return fit_tip(L"REPLAY CAN'T CAPTURE ", game); }

}  // namespace javil
