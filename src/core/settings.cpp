#include "core/settings.h"

#include "core/replay_logic.h"
#include "core/resolution.h"
#include "core/session_files.h"  // clamp_sessions_gb

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>
#include <optional>

namespace javil {
namespace {

struct ResEntry {
  ResolutionCap cap;
  const wchar_t* key;
};
constexpr ResEntry kRes[] = {{ResolutionCap::Original, L"original"}, {ResolutionCap::P2160, L"2160"},
                             {ResolutionCap::P1440, L"1440"},        {ResolutionCap::P1080, L"1080"},
                             {ResolutionCap::P720, L"720"},          {ResolutionCap::P480, L"480"}};
constexpr int kFps[] = {24, 30, 60, 120};
constexpr const wchar_t* kKeyNames[kHotkeyActionCount] = {L"region",     L"desktop_region", L"window",
                                                          L"full_screen", L"screenshot",     L"gif",
                                                          L"save_replay", L"stop",           L"draw",
                                                          L"mark"};
constexpr const wchar_t* kSoundKeys[kSoundSliderCount] = {L"record_start", L"record_stop", L"replay_saved",
                                                  L"screenshot", L"gif"};
constexpr const wchar_t* kTrackLayout = L"2";  // [audio] track_layout; absent in files from before the sound groups
// Distinguishes "key absent" from "key present but empty".
constexpr const wchar_t* kMissing = L"\x01<missing>\x01";

std::optional<std::wstring> read_raw(const std::wstring& path, const wchar_t* section, const wchar_t* key) {
  std::wstring buf(1024, L'\0');
  for (;;) {
    DWORD n = GetPrivateProfileStringW(section, key, kMissing, buf.data(), (DWORD)buf.size(), path.c_str());
    if (n + 1 >= buf.size()) {  // truncated
      buf.resize(buf.size() * 4);
      continue;
    }
    buf.resize(n);
    break;
  }
  if (buf == kMissing) return std::nullopt;
  return buf;
}

std::optional<int> parse_int(const std::wstring& s) {
  if (s.empty()) return std::nullopt;
  wchar_t* end = nullptr;
  long v = std::wcstol(s.c_str(), &end, 10);
  if (end != s.c_str() + s.size()) return std::nullopt;
  return (int)std::clamp(v, -100000L, 100000L);
}

bool read_bool(const std::wstring& p, const wchar_t* sec, const wchar_t* key, bool def) {
  auto v = read_raw(p, sec, key);
  if (!v) return def;
  if (*v == L"0") return false;
  if (*v == L"1") return true;
  return def;
}

// Creates the parent folder and, if the file is absent, an empty UTF-16LE file (BOM only), so that
// WritePrivateProfileStringW keeps it Unicode instead of creating an ANSI file.
bool ensure_utf16_file(const std::wstring& path) {
  if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
  size_t slash = path.find_last_of(L"\\/");
  if (slash != std::wstring::npos && slash > 0) {
    int rc = SHCreateDirectoryExW(nullptr, path.substr(0, slash).c_str(), nullptr);
    if (rc != ERROR_SUCCESS && rc != ERROR_ALREADY_EXISTS && rc != ERROR_FILE_EXISTS) return false;
  }
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_EXISTS;
  const wchar_t bom = 0xFEFF;
  DWORD w = 0;
  bool ok = WriteFile(h, &bom, sizeof bom, &w, nullptr) && w == sizeof bom;
  CloseHandle(h);
  return ok;
}

// Paths joined with '|' (a path cannot contain it); split trims and drops empties.
std::vector<std::wstring> split_paths(const std::wstring& v) {
  std::vector<std::wstring> out;
  size_t pos = 0;
  while (pos <= v.size()) {
    size_t bar = v.find(L'|', pos);
    if (bar == std::wstring::npos) bar = v.size();
    std::wstring item = v.substr(pos, bar - pos);
    const size_t a = item.find_first_not_of(L" \t");
    if (a != std::wstring::npos) out.push_back(item.substr(a, item.find_last_not_of(L" \t") - a + 1));
    pos = bar + 1;
  }
  return out;
}

std::wstring join_paths(const std::vector<std::wstring>& v) {
  std::wstring out;
  for (const auto& p : v) {
    if (!out.empty()) out += L'|';
    out += p;
  }
  return out;
}

}  // namespace

Settings default_settings() {
  Settings s;
  s.hotkeys[(int)HotkeyAction::Region] = Hotkey{MOD_ALT | MOD_SHIFT, 'R'};
  s.hotkeys[(int)HotkeyAction::DesktopRegion] = Hotkey{MOD_ALT | MOD_SHIFT, 'D'};
  s.hotkeys[(int)HotkeyAction::Window] = Hotkey{MOD_ALT | MOD_SHIFT, 'W'};
  s.hotkeys[(int)HotkeyAction::FullScreen] = Hotkey{MOD_ALT | MOD_SHIFT, 'F'};
  s.hotkeys[(int)HotkeyAction::Screenshot] = Hotkey{0, VK_SNAPSHOT};  // Print Screen
  s.hotkeys[(int)HotkeyAction::Gif] = Hotkey{MOD_ALT | MOD_SHIFT, 'G'};
  s.hotkeys[(int)HotkeyAction::SaveReplay] = Hotkey{MOD_ALT | MOD_SHIFT, VK_F10};
  s.hotkeys[(int)HotkeyAction::Stop] = Hotkey{MOD_ALT | MOD_SHIFT, 'S'};
  s.hotkeys[(int)HotkeyAction::Draw] = Hotkey{MOD_ALT | MOD_SHIFT, 'P'};
  s.hotkeys[(int)HotkeyAction::Mark] = Hotkey{MOD_ALT | MOD_SHIFT, 'M'};
  return s;
}

std::vector<std::wstring> clean_app_exes(const std::vector<std::wstring>& names) {
  std::vector<std::wstring> out;
  for (std::wstring n : names) {
    const size_t a = n.find_first_not_of(L" \t");
    if (a == std::wstring::npos) continue;
    n = n.substr(a, n.find_last_not_of(L" \t") - a + 1);
    if (n != kRecordedWindowApp) {
      if (n.size() > 255 || n.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) continue;
      CharLowerBuffW(n.data(), DWORD(n.size()));
    }
    if (std::find(out.begin(), out.end(), n) != out.end()) continue;
    out.push_back(std::move(n));
    if (out.size() == kMaxAppExes) break;
  }
  return out;
}

void set_app_sound(Settings& s, bool on) {
  s.app_sound = on;
  if (on) {
    s.system_sound = false;
    if (s.app_exes.empty()) s.app_exes = {kRecordedWindowApp};
  }
}

void set_system_sound(Settings& s, bool on) {
  s.system_sound = on;
  if (on) s.app_sound = false;
}

int& sound_slider_volume(Settings& s, int slider) {
  switch (slider) {
    case 0: return s.sound_record_start;
    case 1: return s.sound_record_stop;
    case 2: return s.sound_replay_saved;
    case 3: return s.sound_screenshot;
    default: return s.sound_gif;
  }
}

int read_sound_volume(const std::wstring& p, int slider, int fallback) {
  if (slider < 0 || slider >= kSoundSliderCount) return fallback;
  if (auto v = read_raw(p, L"sounds", kSoundKeys[slider]))
    if (auto n = parse_int(*v)) return clamp_sound_volume(*n);
  return fallback;
}

int read_sessions_gb(const std::wstring& p, int fallback) {
  if (auto v = read_raw(p, L"replay", L"sessions_gb"))
    if (auto n = parse_int(*v)) return clamp_sessions_gb(*n);
  return fallback;
}

Sound sound_slider_sound(int slider) {
  constexpr Sound k[kSoundSliderCount] = {Sound::RecordStart, Sound::RecordStop, Sound::ReplaySaved, Sound::Screenshot,
                                          Sound::GifStart};
  return k[std::clamp(slider, 0, kSoundSliderCount - 1)];
}

int sound_volume_for(const Settings& s, Sound sound) {
  switch (sound) {
    case Sound::RecordStart: return s.sound_record_start;
    case Sound::RecordStop: return s.sound_record_stop;
    case Sound::ReplaySaved: return s.sound_replay_saved;
    case Sound::Screenshot: return s.sound_screenshot;
    case Sound::GifStart:
    case Sound::GifStop: return s.sound_gif;
  }
  return 0;
}

int clamp_sound_volume(int v) { return std::clamp((std::clamp(v, 0, 100) + 5) / 10 * 10, 0, 100); }

int clamp_bitrate_mbps(int mbps) {
  const int snapped = int(std::lround(double(mbps) / kBitrateStepMbps)) * kBitrateStepMbps;
  return std::clamp(snapped, kBitrateMinMbps, kBitrateMaxMbps);
}

std::optional<int> bitrate_from_quality_key(std::wstring_view key) {
  if (key == L"standard") return 15;
  if (key == L"high") return 25;
  if (key == L"max") return 40;
  return std::nullopt;
}

std::wstring_view encoder_key(VideoEncoder e) { return e == VideoEncoder::Cpu ? L"cpu" : L"gpu"; }

std::optional<VideoEncoder> encoder_from_key(std::wstring_view key) {
  for (VideoEncoder e : {VideoEncoder::Gpu, VideoEncoder::Cpu})
    if (key == encoder_key(e)) return e;
  return std::nullopt;
}

std::wstring_view camera_aspect_key(CameraAspect a) {
  switch (a) {
    case CameraAspect::Standard: return L"4:3";
    case CameraAspect::Square: return L"1:1";
    default: return L"16:9";
  }
}

std::optional<CameraAspect> camera_aspect_from_key(std::wstring_view key) {
  for (CameraAspect a : {CameraAspect::Wide, CameraAspect::Standard, CameraAspect::Square})
    if (key == camera_aspect_key(a)) return a;
  return std::nullopt;
}

std::wstring_view camera_size_key(CameraSize s) {
  switch (s) {
    case CameraSize::Small: return L"small";
    case CameraSize::Large: return L"large";
    default: return L"medium";
  }
}

std::optional<CameraSize> camera_size_from_key(std::wstring_view key) {
  for (CameraSize s : {CameraSize::Small, CameraSize::Medium, CameraSize::Large})
    if (key == camera_size_key(s)) return s;
  return std::nullopt;
}

std::wstring_view camera_corner_key(CameraCorner c) {
  switch (c) {
    case CameraCorner::TopLeft: return L"top-left";
    case CameraCorner::TopRight: return L"top-right";
    case CameraCorner::BottomLeft: return L"bottom-left";
    default: return L"bottom-right";
  }
}

std::optional<CameraCorner> camera_corner_from_key(std::wstring_view key) {
  for (CameraCorner c : {CameraCorner::TopLeft, CameraCorner::TopRight, CameraCorner::BottomLeft,
                         CameraCorner::BottomRight})
    if (key == camera_corner_key(c)) return c;
  return std::nullopt;
}

std::optional<ResolutionCap> resolution_from_key(std::wstring_view key) {
  for (const auto& e : kRes)
    if (key == e.key) return e.cap;
  return std::nullopt;
}

Settings load_settings(const std::wstring& p) {
  Settings s = default_settings();

  if (auto v = read_raw(p, L"recording", L"resolution")) {
    if (auto cap = resolution_from_key(*v)) s.resolution = *cap;
  }
  if (auto v = read_raw(p, L"recording", L"fps")) {
    if (auto n = parse_int(*v); n && std::find(std::begin(kFps), std::end(kFps), *n) != std::end(kFps)) s.fps = *n;
  }
  bool migrate_quality = false;
  if (auto v = read_raw(p, L"recording", L"bitrate")) {
    if (auto n = parse_int(*v)) s.bitrate_mbps = clamp_bitrate_mbps(*n);
    else migrate_quality = true;  // unreadable: fall back to the old key, if any
  } else {
    migrate_quality = true;
  }
  if (migrate_quality) {  // before the slider: standard, high or max
    if (auto q = read_raw(p, L"recording", L"quality")) {
      // The old formula at the saved resolution and frame rate; "original" asks the primary monitor.
      const Size monitor{GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
      if (auto n = migrated_bitrate_mbps(*q, s.resolution, s.fps, monitor)) s.bitrate_mbps = *n;
    }
  }
  if (auto v = read_raw(p, L"recording", L"encoder")) {
    if (auto e = encoder_from_key(*v)) s.encoder = *e;
  }

  s.drawing = read_bool(p, L"recording", L"drawing", s.drawing);

  s.mic = read_bool(p, L"audio", L"microphone", s.mic);
  s.app_sound = read_bool(p, L"audio", L"application", s.app_sound);
  s.system_sound = read_bool(p, L"audio", L"system", s.system_sound);
  s.noise_suppression = read_bool(p, L"audio", L"noise_suppression", s.noise_suppression);
  if (read_raw(p, L"audio", L"track_layout"))  // without it the key says nothing: see migrate_track_layout
    s.separate_tracks = read_bool(p, L"audio", L"separate_tracks", s.separate_tracks);
  if (s.app_sound && s.system_sound) s.app_sound = false;  // mutually exclusive: keep system
  if (auto v = read_raw(p, L"audio", L"app_exes")) {
    s.app_exes = clean_app_exes(split_paths(*v));
  } else if (auto old = read_raw(p, L"audio", L"app_exe")) {  // the one-app key of older versions
    s.app_exes = old->empty() ? std::vector<std::wstring>{kRecordedWindowApp} : clean_app_exes({*old});
  }
  if (s.app_exes.empty()) s.app_sound = false;
  if (auto v = read_raw(p, L"audio", L"mic_device")) s.mic_device = *v;

  for (size_t i = 0; i < (size_t)kHotkeyActionCount; ++i) {
    auto v = read_raw(p, L"keys", kKeyNames[i]);
    if (!v) continue;
    if (v->empty()) {
      s.hotkeys[i] = Hotkey{};  // explicitly unbound
    } else if (auto h = hotkey_from_string(*v); h && (h->empty() || hotkey_is_allowed(*h))) {
      s.hotkeys[i] = *h;  // includes NONE; a combination Settings would refuse keeps the default
    }
  }
  // An ini from before the DRAW key had no [keys] draw: its default is taken only if no other action has it already
  // (else NONE), so an upgrade never binds two actions to one combination.
  constexpr auto kDraw = HotkeyAction::Draw;
  if (!read_raw(p, L"keys", kKeyNames[size_t(kDraw)]) && find_conflict(s.hotkeys, kDraw, s.hotkeys[size_t(kDraw)]))
    s.hotkeys[size_t(kDraw)] = Hotkey{};

  // Same rule for SAVE REPLAY: an ini from before it takes the default only if no other action holds it.
  constexpr auto kReplayKey = HotkeyAction::SaveReplay;
  if (!read_raw(p, L"keys", kKeyNames[size_t(kReplayKey)]) &&
      find_conflict(s.hotkeys, kReplayKey, s.hotkeys[size_t(kReplayKey)]))
    s.hotkeys[size_t(kReplayKey)] = Hotkey{};

  // And for MARK A MOMENT.
  constexpr auto kMark = HotkeyAction::Mark;
  if (!read_raw(p, L"keys", kKeyNames[size_t(kMark)]) && find_conflict(s.hotkeys, kMark, s.hotkeys[size_t(kMark)]))
    s.hotkeys[size_t(kMark)] = Hotkey{};

  s.replay = read_bool(p, L"replay", L"replay", s.replay);
  if (auto v = read_raw(p, L"replay", L"replay_minutes")) {
    if (auto n = parse_int(*v)) s.replay_minutes = clamp_replay_minutes(*n);
  }
  s.replay_mic = read_bool(p, L"replay", L"replay_mic", s.replay_mic);
  // 1.9.0 files only have desktop=1; mode= wins, and an unknown value reads as GAMES.
  if (read_bool(p, L"replay", L"desktop", false)) s.replay_mode = ReplayMode::Desktop;
  if (auto v = read_raw(p, L"replay", L"mode")) {
    s.replay_mode = *v == L"auto" ? ReplayMode::Auto : *v == L"desktop" ? ReplayMode::Desktop : ReplayMode::Games;
  }
  s.replay_camera = read_bool(p, L"replay", L"camera", s.replay_camera);
  s.sessions = read_bool(p, L"replay", L"sessions", s.sessions);
  s.sessions_gb = read_sessions_gb(p, s.sessions_gb);
  if (auto v = read_raw(p, L"replay", L"replay_games")) s.replay_games = split_paths(*v);
  if (auto v = read_raw(p, L"replay", L"replay_excluded")) s.replay_excluded = split_paths(*v);

  if (auto v = read_raw(p, L"general", L"theme")) {
    if (auto t = theme_from_key(*v)) s.theme = *t;
  }
  if (auto v = read_raw(p, L"general", L"save_dir")) s.save_dir = *v;
  s.start_with_windows = read_bool(p, L"general", L"start_with_windows", s.start_with_windows);
  s.skip_intro = read_bool(p, L"general", L"skip_intro", s.skip_intro);
  s.keep_copied_shots = read_bool(p, L"general", L"keep_copied_shots", s.keep_copied_shots);
  // Sounds. An ini from before them had a save chime: its volume becomes RECORD STOP's and REPLAY SAVED's, when it was on.
  if (read_bool(p, L"general", L"chime", false)) {
    int old = 60;
    if (auto v = read_raw(p, L"general", L"chime_volume"))
      if (auto n = parse_int(*v)) old = clamp_sound_volume(*n);
    s.sound_record_stop = old;
    s.sound_replay_saved = old;  // it also played after a replay was saved
  }
  for (int i = 0; i < kSoundSliderCount; ++i) {
    if (auto v = read_raw(p, L"sounds", kSoundKeys[i]))
      if (auto n = parse_int(*v)) sound_slider_volume(s, i) = clamp_sound_volume(*n);
  }

  s.camera = read_bool(p, L"camera", L"enabled", s.camera);
  if (auto v = read_raw(p, L"camera", L"device")) s.camera_device = *v;
  if (auto v = read_raw(p, L"camera", L"name")) s.camera_name = *v;
  if (auto v = read_raw(p, L"camera", L"resolution")) {  // "WxH", each side 16..8192
    size_t x = v->find(L'x');
    if (x != std::wstring::npos) {
      auto cw = parse_int(v->substr(0, x));
      auto ch = parse_int(v->substr(x + 1));
      if (cw && ch && *cw >= 16 && *cw <= 8192 && *ch >= 16 && *ch <= 8192) {
        s.camera_w = *cw;
        s.camera_h = *ch;
      }
    }
  }
  if (auto v = read_raw(p, L"camera", L"aspect")) {
    if (auto a = camera_aspect_from_key(*v)) s.camera_aspect = *a;
  }
  if (auto v = read_raw(p, L"camera", L"size")) {
    if (auto z = camera_size_from_key(*v)) s.camera_size = *z;
  }
  if (auto v = read_raw(p, L"camera", L"position")) {
    if (auto c = camera_corner_from_key(*v)) s.camera_corner = *c;
  }
  s.camera_on_screen = read_bool(p, L"camera", L"on_screen", s.camera_on_screen);
  return s;
}

bool migrate_track_layout(const std::wstring& p) {
  if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES || read_raw(p, L"audio", L"track_layout")) return false;
  auto w = [&](const wchar_t* key, const wchar_t* v) {
    return WritePrivateProfileStringW(L"audio", key, v, p.c_str()) != 0;
  };
  // The layout goes last: if a write fails, the next start does it all again.
  return w(L"separate_tracks", L"1") && w(L"tracks_notice", L"1") && w(L"track_layout", kTrackLayout);
}

bool tracks_notice_waits(const std::wstring& p) { return read_bool(p, L"audio", L"tracks_notice", false); }

void clear_tracks_notice(const std::wstring& p) {
  WritePrivateProfileStringW(L"audio", L"tracks_notice", nullptr, p.c_str());
}

bool refresh_game_lists(const std::wstring& p, Settings& s) {
  if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
  const auto list = [&](const wchar_t* key) { return split_paths(read_raw(p, L"replay", key).value_or(L"")); };
  std::vector<std::wstring> games = list(L"replay_games"), excluded = list(L"replay_excluded");
  if (games == s.replay_games && excluded == s.replay_excluded) return false;
  s.replay_games = std::move(games);
  s.replay_excluded = std::move(excluded);
  return true;
}

bool ensure_settings_file(const std::wstring& p) {
  const bool made = GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES;
  return ensure_utf16_file(p) &&
         (!made || WritePrivateProfileStringW(L"audio", L"track_layout", kTrackLayout, p.c_str()) != 0);
}

bool save_settings(const std::wstring& p, const Settings& s) {
  if (!ensure_utf16_file(p)) return false;
  bool ok = true;
  auto w = [&](const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    ok = WritePrivateProfileStringW(sec, key, v.c_str(), p.c_str()) != 0 && ok;
  };
  auto b = [](bool v) { return std::wstring(v ? L"1" : L"0"); };

  std::wstring res = L"original";
  for (const auto& e : kRes)
    if (e.cap == s.resolution) res = e.key;
  w(L"recording", L"resolution", res);
  w(L"recording", L"fps", std::to_wstring(s.fps));
  w(L"recording", L"bitrate", std::to_wstring(s.bitrate_mbps));
  WritePrivateProfileStringW(L"recording", L"quality", nullptr, p.c_str());  // the old key, if any
  w(L"recording", L"encoder", std::wstring(encoder_key(s.encoder)));

  w(L"recording", L"drawing", b(s.drawing));

  w(L"audio", L"microphone", b(s.mic));
  w(L"audio", L"application", b(s.app_sound));
  w(L"audio", L"system", b(s.system_sound));
  w(L"audio", L"noise_suppression", b(s.noise_suppression));
  w(L"audio", L"separate_tracks", b(s.separate_tracks));
  w(L"audio", L"track_layout", kTrackLayout);
  w(L"audio", L"app_exes", join_paths(s.app_exes));
  WritePrivateProfileStringW(L"audio", L"app_exe", nullptr, p.c_str());  // the old key, if any
  w(L"audio", L"mic_device", s.mic_device);

  for (size_t i = 0; i < (size_t)kHotkeyActionCount; ++i) w(L"keys", kKeyNames[i], hotkey_to_string(s.hotkeys[i]));

  w(L"replay", L"replay", b(s.replay));
  w(L"replay", L"replay_minutes", std::to_wstring(clamp_replay_minutes(s.replay_minutes)));
  w(L"replay", L"replay_mic", b(s.replay_mic));
  w(L"replay", L"sessions", b(s.sessions));
  w(L"replay", L"sessions_gb", std::to_wstring(clamp_sessions_gb(s.sessions_gb)));
  w(L"replay", L"mode", s.replay_mode == ReplayMode::Auto ? L"auto" : s.replay_mode == ReplayMode::Desktop ? L"desktop" : L"games");
  w(L"replay", L"desktop", b(replay_films_screen(s.replay_mode)));  // what a 1.9.0 build reads
  w(L"replay", L"camera", b(s.replay_camera));
  w(L"replay", L"replay_games", join_paths(s.replay_games));
  w(L"replay", L"replay_excluded", join_paths(s.replay_excluded));

  w(L"general", L"theme", std::wstring(theme_key(s.theme)));
  w(L"general", L"save_dir", s.save_dir);
  w(L"general", L"start_with_windows", b(s.start_with_windows));
  w(L"general", L"skip_intro", b(s.skip_intro));
  w(L"general", L"keep_copied_shots", b(s.keep_copied_shots));
  WritePrivateProfileStringW(L"general", L"chime", nullptr, p.c_str());  // the old keys, if any
  WritePrivateProfileStringW(L"general", L"chime_volume", nullptr, p.c_str());
  const int vols[kSoundSliderCount] = {s.sound_record_start, s.sound_record_stop, s.sound_replay_saved,
                                       s.sound_screenshot, s.sound_gif};
  for (int i = 0; i < kSoundSliderCount; ++i) w(L"sounds", kSoundKeys[i], std::to_wstring(clamp_sound_volume(vols[i])));

  w(L"camera", L"enabled", b(s.camera));
  w(L"camera", L"device", s.camera_device);
  w(L"camera", L"name", s.camera_name);
  w(L"camera", L"resolution", std::to_wstring(s.camera_w) + L"x" + std::to_wstring(s.camera_h));
  w(L"camera", L"aspect", std::wstring(camera_aspect_key(s.camera_aspect)));
  w(L"camera", L"size", std::wstring(camera_size_key(s.camera_size)));
  w(L"camera", L"position", std::wstring(camera_corner_key(s.camera_corner)));
  w(L"camera", L"on_screen", b(s.camera_on_screen));
  return ok;
}

std::wstring settings_path() {
  PWSTR raw = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &raw)) && raw) out = raw;
  CoTaskMemFree(raw);
  return out + L"\\javil\\settings.ini";
}

}  // namespace javil
