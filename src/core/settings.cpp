#include "core/settings.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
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
                                                          L"stop"};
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

}  // namespace

Settings default_settings() {
  Settings s;
  s.hotkeys[(int)HotkeyAction::Region] = Hotkey{MOD_ALT | MOD_SHIFT, 'R'};
  s.hotkeys[(int)HotkeyAction::DesktopRegion] = Hotkey{MOD_ALT | MOD_SHIFT, 'D'};
  s.hotkeys[(int)HotkeyAction::Window] = Hotkey{MOD_ALT | MOD_SHIFT, 'W'};
  s.hotkeys[(int)HotkeyAction::FullScreen] = Hotkey{MOD_ALT | MOD_SHIFT, 'F'};
  s.hotkeys[(int)HotkeyAction::Screenshot] = Hotkey{0, VK_SNAPSHOT};  // Print Screen
  s.hotkeys[(int)HotkeyAction::Gif] = Hotkey{MOD_ALT | MOD_SHIFT, 'G'};
  s.hotkeys[(int)HotkeyAction::Stop] = Hotkey{MOD_ALT | MOD_SHIFT, 'S'};
  return s;
}

void set_app_sound(Settings& s, bool on) {
  s.app_sound = on;
  if (on) s.system_sound = false;
}

void set_system_sound(Settings& s, bool on) {
  s.system_sound = on;
  if (on) s.app_sound = false;
}

std::wstring_view quality_key(Quality q) {
  switch (q) {
    case Quality::High: return L"high";
    case Quality::Max: return L"max";
    default: return L"standard";
  }
}

std::optional<Quality> quality_from_key(std::wstring_view key) {
  for (Quality q : {Quality::Standard, Quality::High, Quality::Max})
    if (key == quality_key(q)) return q;
  return std::nullopt;
}

std::wstring_view encoder_key(VideoEncoder e) { return e == VideoEncoder::Cpu ? L"cpu" : L"gpu"; }

std::optional<VideoEncoder> encoder_from_key(std::wstring_view key) {
  for (VideoEncoder e : {VideoEncoder::Gpu, VideoEncoder::Cpu})
    if (key == encoder_key(e)) return e;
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
  if (auto v = read_raw(p, L"recording", L"quality")) {
    if (auto q = quality_from_key(*v)) s.quality = *q;
  }
  if (auto v = read_raw(p, L"recording", L"encoder")) {
    if (auto e = encoder_from_key(*v)) s.encoder = *e;
  }

  s.mic = read_bool(p, L"audio", L"microphone", s.mic);
  s.app_sound = read_bool(p, L"audio", L"application", s.app_sound);
  s.system_sound = read_bool(p, L"audio", L"system", s.system_sound);
  if (s.app_sound && s.system_sound) s.app_sound = false;  // mutually exclusive: keep system
  if (auto v = read_raw(p, L"audio", L"app_exe")) s.app_exe = *v;

  for (size_t i = 0; i < (size_t)kHotkeyActionCount; ++i) {
    auto v = read_raw(p, L"keys", kKeyNames[i]);
    if (!v) continue;
    if (v->empty()) {
      s.hotkeys[i] = Hotkey{};  // explicitly unbound
    } else if (auto h = hotkey_from_string(*v); h && (h->empty() || hotkey_is_allowed(*h))) {
      s.hotkeys[i] = *h;  // includes NONE; a combination Settings would refuse keeps the default
    }
  }

  if (auto v = read_raw(p, L"general", L"theme")) {
    if (auto t = theme_from_key(*v)) s.theme = *t;
  }
  if (auto v = read_raw(p, L"general", L"save_dir")) s.save_dir = *v;
  s.start_with_windows = read_bool(p, L"general", L"start_with_windows", s.start_with_windows);
  s.chime = read_bool(p, L"general", L"chime", s.chime);
  if (auto v = read_raw(p, L"general", L"chime_volume")) {
    if (auto n = parse_int(*v)) s.chime_volume = std::clamp(*n, 0, 100);
  }
  return s;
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
  w(L"recording", L"quality", std::wstring(quality_key(s.quality)));
  w(L"recording", L"encoder", std::wstring(encoder_key(s.encoder)));

  w(L"audio", L"microphone", b(s.mic));
  w(L"audio", L"application", b(s.app_sound));
  w(L"audio", L"system", b(s.system_sound));
  w(L"audio", L"app_exe", s.app_exe);

  for (size_t i = 0; i < (size_t)kHotkeyActionCount; ++i) w(L"keys", kKeyNames[i], hotkey_to_string(s.hotkeys[i]));

  w(L"general", L"theme", std::wstring(theme_key(s.theme)));
  w(L"general", L"save_dir", s.save_dir);
  w(L"general", L"start_with_windows", b(s.start_with_windows));
  w(L"general", L"chime", b(s.chime));
  w(L"general", L"chime_volume", std::to_wstring(std::clamp(s.chime_volume, 0, 100)));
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
