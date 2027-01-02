#include "check.h"
#include "core/settings.h"

using namespace javil;

TEST(settings_defaults) {
  auto s = default_settings();
  CHECK(s.resolution == ResolutionCap::Original);
  CHECK_EQ(s.fps, 60);
  CHECK_EQ(s.bitrate_mbps, 15);
  CHECK(s.encoder == VideoEncoder::Gpu);
  CHECK(!s.mic && !s.app_sound && !s.system_sound);
  CHECK(s.theme == ThemeId::Monochrome);
  CHECK(!s.start_with_windows);
  CHECK_EQ(s.sound_record_start, 60);
  CHECK_EQ(s.sound_record_stop, 60);
  CHECK_EQ(s.sound_replay_saved, 60);
  CHECK_EQ(s.sound_screenshot, 60);
  CHECK_EQ(s.sound_gif, 60);
  CHECK(hotkey_to_string(s.hotkeys[(int)HotkeyAction::Stop]) == L"ALT+SHIFT+S");
  CHECK(s.drawing);
  CHECK((s.hotkeys[(int)HotkeyAction::Draw] == Hotkey{MOD_ALT | MOD_SHIFT, 'P'}));
}

TEST(settings_drawing_ini) {
  auto tmp = javil_test::tmp_path(L"draw.ini");
  CHECK(load_settings(tmp).drawing);  // missing file
  auto put = [&](const wchar_t* sec, const wchar_t* key, const wchar_t* v) {
    WritePrivateProfileStringW(sec, key, v, tmp.c_str());
    return load_settings(tmp);
  };
  DeleteFileW(tmp.c_str());
  CHECK(put(L"recording", L"fps", L"60").drawing);  // key absent
  CHECK(!put(L"recording", L"drawing", L"0").drawing);
  CHECK(put(L"recording", L"drawing", L"banana").drawing);  // garbage keeps the default
  auto s = default_settings();
  s.drawing = false;
  s.hotkeys[(int)HotkeyAction::Draw] = Hotkey{MOD_CONTROL | MOD_SHIFT, 'D'};
  CHECK(save_settings(tmp, s));
  auto r = load_settings(tmp);
  CHECK(!r.drawing);
  CHECK((r.hotkeys[(int)HotkeyAction::Draw] == Hotkey{MOD_CONTROL | MOD_SHIFT, 'D'}));
  DeleteFileW(tmp.c_str());
  CHECK(put(L"keys", L"draw", L"NONE").hotkeys[(int)HotkeyAction::Draw].empty());
  DeleteFileW(tmp.c_str());
}

TEST(settings_draw_default_never_collides) {  // an upgrade: [keys] draw absent, a capture action already on Alt+Shift+P
  auto tmp = javil_test::tmp_path(L"drawkey.ini");
  const Hotkey P{MOD_ALT | MOD_SHIFT, 'P'};
  auto load_with = [&](const wchar_t* key, const wchar_t* v) {
    DeleteFileW(tmp.c_str());
    WritePrivateProfileStringW(L"keys", key, v, tmp.c_str());
    return load_settings(tmp);
  };
  Settings r = load_with(L"region", L"ALT+SHIFT+P");
  CHECK(r.hotkeys[(int)HotkeyAction::Region] == P);
  CHECK(r.hotkeys[(int)HotkeyAction::Draw].empty());  // absent and taken: NONE
  r = load_with(L"region", L"ALT+SHIFT+Q");
  CHECK(r.hotkeys[(int)HotkeyAction::Draw] == P);  // absent and free: the default
  r = load_with(L"stop", L"ALT+SHIFT+P");
  CHECK(r.hotkeys[(int)HotkeyAction::Draw].empty());  // Stop counts too
  WritePrivateProfileStringW(L"keys", L"draw", L"ALT+SHIFT+P", tmp.c_str());
  r = load_settings(tmp);
  CHECK(r.hotkeys[(int)HotkeyAction::Draw] == P);  // set explicitly: kept, even though it collides
  CHECK(r.hotkeys[(int)HotkeyAction::Stop] == P);
  WritePrivateProfileStringW(L"keys", L"draw", L"CTRL+SHIFT+D", tmp.c_str());
  r = load_settings(tmp);
  CHECK((r.hotkeys[(int)HotkeyAction::Draw] == Hotkey{MOD_CONTROL | MOD_SHIFT, 'D'}));
  DeleteFileW(tmp.c_str());
}

TEST(settings_roundtrip) {
  auto tmp = javil_test::tmp_path(L"rt.ini");
  auto s = default_settings();
  s.resolution = ResolutionCap::P720;
  s.fps = 120;
  s.bitrate_mbps = 40;
  s.encoder = VideoEncoder::Cpu;
  s.mic = true;
  set_app_sound(s, true);
  s.app_exes = {kRecordedWindowApp, L"spotify.exe", L"vlc.exe"};
  s.theme = ThemeId::Paper;
  s.sound_record_start = 10;
  s.sound_record_stop = 0;
  s.sound_replay_saved = 30;
  s.sound_screenshot = 90;
  s.sound_gif = 100;
  s.start_with_windows = true;
  s.hotkeys[0] = Hotkey{};
  CHECK(save_settings(tmp, s));
  auto r = load_settings(tmp);
  CHECK(r.resolution == ResolutionCap::P720);
  CHECK_EQ(r.fps, 120);
  CHECK_EQ(r.bitrate_mbps, 40);
  CHECK(r.encoder == VideoEncoder::Cpu);
  CHECK(r.mic && r.app_sound && !r.system_sound);
  CHECK((r.app_exes == std::vector<std::wstring>{kRecordedWindowApp, L"spotify.exe", L"vlc.exe"}));
  CHECK(r.theme == ThemeId::Paper);
  CHECK_EQ(r.sound_record_start, 10);
  CHECK_EQ(r.sound_record_stop, 0);
  CHECK_EQ(r.sound_replay_saved, 30);
  CHECK_EQ(r.sound_screenshot, 90);
  CHECK_EQ(r.sound_gif, 100);
  CHECK(r.start_with_windows);
  CHECK(r.hotkeys[0].empty());
  CHECK(r.hotkeys[4] == s.hotkeys[4]);
  DeleteFileW(tmp.c_str());
}

TEST(settings_unicode_save_dir_roundtrip) {
  // The file does not exist yet: save_settings must create it as UTF-16, not ANSI.
  // Characters are outside cp1252, so an ANSI file could not round-trip them.
  auto tmp = javil_test::tmp_path(L"uni.ini");
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  s.save_dir = L"D:\\\u0412\u0438\u0434\u0435\u043e\\\u4e2d\u6587";
  CHECK(save_settings(tmp, s));
  CHECK(load_settings(tmp).save_dir == s.save_dir);
  unsigned char head[2] = {0, 0};
  DWORD got = 0;
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                         nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  if (h != INVALID_HANDLE_VALUE) {
    ReadFile(h, head, 2, &got, nullptr);
    CloseHandle(h);
  }
  CHECK(got == 2 && head[0] == 0xFF && head[1] == 0xFE);
  DeleteFileW(tmp.c_str());
}

TEST(settings_creates_parent_folder) {
  auto dir = javil_test::tmp_path(L"newdir");
  auto path = dir + L"\\sub\\s.ini";
  CHECK(save_settings(path, default_settings()));
  CHECK_EQ(load_settings(path).fps, 60);
  DeleteFileW(path.c_str());
}

TEST(settings_garbage_falls_back_per_key) {
  auto tmp = javil_test::tmp_path(L"garbage.ini");
  javil_test::write_file(tmp,
                         L"[recording]\nfps=77\nresolution=8k\nquality=ultra\nbitrate=lots\nencoder=fpga\n[general]\ntheme=pink\n\n[sounds]\nrecord_start=900\nrecord_stop=-5\nreplay_saved=44\nscreenshot=loud\n"
                         L"[keys]\nregion=ALT+BANANA\n");
  auto r = load_settings(tmp);
  CHECK_EQ(r.fps, 60);
  CHECK(r.resolution == ResolutionCap::Original);
  CHECK_EQ(r.bitrate_mbps, 15);
  CHECK(r.encoder == VideoEncoder::Gpu);
  CHECK(r.theme == ThemeId::Monochrome);
  CHECK_EQ(r.sound_record_start, 100);  // clamped
  CHECK_EQ(r.sound_record_stop, 0);
  CHECK_EQ(r.sound_replay_saved, 40);   // rounded to a step of 10
  CHECK_EQ(r.sound_screenshot, 60);     // garbage: the default
  CHECK_EQ(r.sound_gif, 60);
  CHECK(hotkey_to_string(r.hotkeys[0]) == L"ALT+SHIFT+R");
  DeleteFileW(tmp.c_str());
}

TEST(settings_empty_or_none_key_is_unbound) {
  auto tmp = javil_test::tmp_path(L"none.ini");
  javil_test::write_file(tmp, L"[keys]\nregion=\nstop=NONE\n");
  auto r = load_settings(tmp);
  CHECK(r.hotkeys[(int)HotkeyAction::Region].empty());
  CHECK(r.hotkeys[(int)HotkeyAction::Stop].empty());
  CHECK(hotkey_to_string(r.hotkeys[(int)HotkeyAction::Window]) == L"ALT+SHIFT+W");
  DeleteFileW(tmp.c_str());
}

TEST(settings_missing_file_is_defaults) { CHECK_EQ(load_settings(L"C:\\nope\\x.ini").fps, 60); }

TEST(settings_audio_exclusive) {
  auto tmp = javil_test::tmp_path(L"audio.ini");
  auto s = default_settings();
  set_app_sound(s, true);
  set_system_sound(s, true);
  CHECK(!s.app_sound && s.system_sound);
  javil_test::write_file(tmp, L"[audio]\napplication=1\nsystem=1\n");
  auto r = load_settings(tmp);
  CHECK(!r.app_sound && r.system_sound);
  DeleteFileW(tmp.c_str());
}

TEST(settings_path_is_under_appdata) {
  auto p = settings_path();
  const std::wstring tail = L"\\javil\\settings.ini";
  CHECK(p.size() > tail.size() && p.substr(p.size() - tail.size()) == tail);
}

TEST(settings_disallowed_keys_fall_back_to_defaults) {  // a hand-edited ini can't bind what Settings refuses
  auto tmp = javil_test::tmp_path(L"badkeys.ini");
  javil_test::write_file(tmp, L"[keys]\nregion=A\nwindow=ALT+F4\ndesktop_region=CTRL+ALT+X\nfull_screen=PRTSC\nstop=\n");
  auto r = load_settings(tmp);
  CHECK(hotkey_to_string(r.hotkeys[(int)HotkeyAction::Region]) == L"A");            // a single key is allowed: kept
  CHECK(hotkey_to_string(r.hotkeys[(int)HotkeyAction::Window]) == L"ALT+SHIFT+W");   // Alt+F4
  CHECK(hotkey_to_string(r.hotkeys[(int)HotkeyAction::DesktopRegion]) == L"CTRL+ALT+X");  // allowed: kept
  CHECK(hotkey_to_string(r.hotkeys[(int)HotkeyAction::FullScreen]) == L"PRTSC");     // PrintScreen alone is allowed
  CHECK(r.hotkeys[(int)HotkeyAction::Stop].empty());                                  // unbound stays unbound
  DeleteFileW(tmp.c_str());
}

TEST(settings_encoder_keys) {
  CHECK(encoder_key(VideoEncoder::Gpu) == L"gpu");
  CHECK(encoder_key(VideoEncoder::Cpu) == L"cpu");
  for (VideoEncoder e : {VideoEncoder::Gpu, VideoEncoder::Cpu}) CHECK(encoder_from_key(encoder_key(e)) == e);
  CHECK(!encoder_from_key(L"GPU").has_value());
}

TEST(bitrate_clamps_and_snaps) {
  CHECK_EQ(clamp_bitrate_mbps(15), 15);
  CHECK_EQ(clamp_bitrate_mbps(0), 5);
  CHECK_EQ(clamp_bitrate_mbps(-40), 5);
  CHECK_EQ(clamp_bitrate_mbps(3), 5);
  CHECK_EQ(clamp_bitrate_mbps(7), 5);
  CHECK_EQ(clamp_bitrate_mbps(8), 10);
  CHECK_EQ(clamp_bitrate_mbps(22), 20);
  CHECK_EQ(clamp_bitrate_mbps(23), 25);
  CHECK_EQ(clamp_bitrate_mbps(100), 100);
  CHECK_EQ(clamp_bitrate_mbps(103), 100);
  CHECK_EQ(clamp_bitrate_mbps(5000), 100);
}

TEST(bitrate_from_old_quality_keys) {
  CHECK_EQ(*bitrate_from_quality_key(L"standard"), 15);
  CHECK_EQ(*bitrate_from_quality_key(L"high"), 25);
  CHECK_EQ(*bitrate_from_quality_key(L"max"), 40);
  CHECK(!bitrate_from_quality_key(L"HIGH").has_value());
  CHECK(!bitrate_from_quality_key(L"").has_value());
}

TEST(settings_bitrate_ini) {
  auto tmp = javil_test::tmp_path(L"bitrate.ini");
  javil_test::write_file(tmp, L"[recording]\nbitrate=27\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 25);  // snapped
  javil_test::write_file(tmp, L"[recording]\nbitrate=500\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 100);
  javil_test::write_file(tmp, L"[recording]\nbitrate=60\nquality=max\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 60);  // the new key wins
  javil_test::write_file(tmp, L"[recording]\nresolution=1080\nfps=60\nbitrate=lots\nquality=high\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 25);  // unreadable bitrate: the old key still counts
  javil_test::write_file(tmp, L"[recording]\nresolution=1080\nfps=60\nbitrate=\nquality=max\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 40);
  javil_test::write_file(tmp, L"[recording]\nbitrate=lots\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 15);
  DeleteFileW(tmp.c_str());
}

TEST(settings_migrate_quality_to_bitrate) {
  auto tmp = javil_test::tmp_path(L"migrate.ini");
  // the old formula at 1080p60: 0.12, 0.20 and 0.32 bits per pixel
  const wchar_t* head = L"[recording]\nresolution=1080\nfps=60\n";
  javil_test::write_file(tmp, std::wstring(head) + L"quality=high\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 25);
  javil_test::write_file(tmp, std::wstring(head) + L"quality=max\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 40);
  javil_test::write_file(tmp, std::wstring(head) + L"quality=standard\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 15);
  javil_test::write_file(tmp, std::wstring(head) + L"quality=ultra\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 15);
  // upgraders keep what they had: 1440p at 120 fps on max was clamped to 100
  javil_test::write_file(tmp, L"[recording]\nresolution=1440\nfps=120\nquality=max\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 100);
  javil_test::write_file(tmp, L"[recording]\nresolution=2160\nfps=60\nquality=standard\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 60);
  // an unreadable bitrate falls back to quality
  javil_test::write_file(tmp, std::wstring(head) + L"bitrate=lots\nquality=high\n");
  CHECK_EQ(load_settings(tmp).bitrate_mbps, 25);
  // Saving writes only bitrate and drops the old key.
  javil_test::write_file(tmp, std::wstring(head) + L"quality=max\n");
  CHECK(save_settings(tmp, load_settings(tmp)));
  wchar_t buf[32] = {};
  GetPrivateProfileStringW(L"recording", L"quality", L"gone", buf, 32, tmp.c_str());
  CHECK(std::wstring(buf) == L"gone");
  GetPrivateProfileStringW(L"recording", L"bitrate", L"", buf, 32, tmp.c_str());
  CHECK(std::wstring(buf) == L"40");
  DeleteFileW(tmp.c_str());
}

TEST(settings_camera_round_trip) {
  auto tmp = javil_test::tmp_path(L"cam.ini");
  Settings s = default_settings();
  CHECK(!s.camera && s.camera_w == 1280 && s.camera_h == 720 && s.camera_on_screen);
  CHECK(s.camera_aspect == CameraAspect::Wide && s.camera_size == CameraSize::Medium &&
        s.camera_corner == CameraCorner::BottomRight && s.mic_device.empty());
  s.camera = true;
  s.camera_device = L"\\\\?\\usb#cam";
  s.camera_name = L"Cam";
  s.camera_w = 640;
  s.camera_h = 480;
  s.camera_aspect = CameraAspect::Square;
  s.camera_size = CameraSize::Large;
  s.camera_corner = CameraCorner::TopLeft;
  s.camera_on_screen = false;
  s.mic_device = L"{0.0.1.00000000}.{x}";
  CHECK(save_settings(tmp, s));
  Settings r = load_settings(tmp);
  CHECK(r.camera && r.camera_device == s.camera_device && r.camera_name == s.camera_name);
  CHECK(r.camera_w == 640 && r.camera_h == 480 && r.camera_aspect == CameraAspect::Square);
  CHECK(r.camera_size == CameraSize::Large && r.camera_corner == CameraCorner::TopLeft);
  CHECK(!r.camera_on_screen && r.mic_device == s.mic_device);
  DeleteFileW(tmp.c_str());
}

TEST(settings_camera_bad_values_fall_back) {
  auto tmp = javil_test::tmp_path(L"cambad.ini");
  auto put = [&](const wchar_t* key, const wchar_t* v) { WritePrivateProfileStringW(L"camera", key, v, tmp.c_str()); };
  put(L"resolution", L"12x720");
  put(L"aspect", L"21:9");
  put(L"size", L"huge");
  put(L"position", L"middle");
  Settings r = load_settings(tmp);
  CHECK(r.camera_w == 1280 && r.camera_h == 720);
  CHECK(r.camera_aspect == CameraAspect::Wide && r.camera_size == CameraSize::Medium);
  CHECK(r.camera_corner == CameraCorner::BottomRight);
  put(L"resolution", L"640x480");
  r = load_settings(tmp);
  CHECK(r.camera_w == 640 && r.camera_h == 480);
  put(L"resolution", L"640");
  r = load_settings(tmp);
  CHECK(r.camera_w == 1280 && r.camera_h == 720);
  put(L"resolution", L"9000x480");
  r = load_settings(tmp);
  CHECK(r.camera_w == 1280 && r.camera_h == 720);
  DeleteFileW(tmp.c_str());
}

TEST(settings_replay_defaults) {
  auto s = default_settings();
  CHECK(!s.replay);
  CHECK_EQ(s.replay_minutes, 10);
  CHECK(!s.replay_mic);
  CHECK(s.replay_games.empty() && s.replay_excluded.empty());
  CHECK((s.hotkeys[(int)HotkeyAction::SaveReplay] == Hotkey{MOD_ALT | MOD_SHIFT, VK_F10}));
}

TEST(settings_replay_round_trip) {
  auto tmp = javil_test::tmp_path(L"replay_rt.ini");
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  s.replay = true;
  s.replay_minutes = 37;
  s.replay_mic = true;
  s.replay_games = {L"D:\\Games\\One", L"E:\\Library\\Two Games"};
  s.replay_excluded = {L"D:\\Games\\One\\tools"};
  s.hotkeys[(int)HotkeyAction::SaveReplay] = Hotkey{MOD_CONTROL, VK_F9};
  CHECK(save_settings(tmp, s));
  auto r = load_settings(tmp);
  CHECK(r.replay && r.replay_mic);
  CHECK_EQ(r.replay_minutes, 37);
  CHECK(r.replay_games == s.replay_games);
  CHECK(r.replay_excluded == s.replay_excluded);
  CHECK((r.hotkeys[(int)HotkeyAction::SaveReplay] == Hotkey{MOD_CONTROL, VK_F9}));
  DeleteFileW(tmp.c_str());
}

TEST(settings_sessions) {
  const Settings d = default_settings();
  CHECK(!d.sessions);
  CHECK_EQ(d.sessions_gb, 50);
  auto tmp = javil_test::tmp_path(L"sessions.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"replay", L"1", tmp.c_str());
  CHECK(!load_settings(tmp).sessions);
  CHECK_EQ(load_settings(tmp).sessions_gb, 50);
  for (const auto& [text, gb] : std::vector<std::pair<const wchar_t*, int>>{{L"7", 10}, {L"504", 500}, {L"55", 60}, {L"x", 50}}) {
    WritePrivateProfileStringW(L"replay", L"sessions_gb", text, tmp.c_str());
    CHECK_EQ(load_settings(tmp).sessions_gb, gb);
  }
  Settings s = d;
  s.sessions = true;
  s.sessions_gb = 120;
  CHECK(save_settings(tmp, s));
  CHECK(load_settings(tmp).sessions);
  CHECK_EQ(load_settings(tmp).sessions_gb, 120);
  DeleteFileW(tmp.c_str());
}

TEST(settings_replay_list_parsing) {
  auto tmp = javil_test::tmp_path(L"replay_list.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"replay_games", L" D:\\A | |E:\\B ||", tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"replay_excluded", L"", tmp.c_str());
  auto r = load_settings(tmp);
  CHECK((r.replay_games == std::vector<std::wstring>{L"D:\\A", L"E:\\B"}));
  CHECK(r.replay_excluded.empty());
  DeleteFileW(tmp.c_str());
}

TEST(settings_replay_minutes_out_of_range) {
  auto tmp = javil_test::tmp_path(L"replay_min.ini");
  for (const wchar_t* v : {L"0", L"61", L"abc", L"-5", L""}) {
    DeleteFileW(tmp.c_str());
    WritePrivateProfileStringW(L"replay", L"replay_minutes", v, tmp.c_str());
    CHECK_EQ(load_settings(tmp).replay_minutes, 10);
  }
  for (const wchar_t* v : {L"1", L"60", L"20"}) {
    DeleteFileW(tmp.c_str());
    WritePrivateProfileStringW(L"replay", L"replay_minutes", v, tmp.c_str());
    CHECK_EQ(load_settings(tmp).replay_minutes, _wtoi(v));
  }
  DeleteFileW(tmp.c_str());
}

TEST(settings_old_ini_without_replay_loads_defaults) {
  auto tmp = javil_test::tmp_path(L"replay_old.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"recording", L"fps", L"30", tmp.c_str());
  WritePrivateProfileStringW(L"keys", L"region", L"ALT+SHIFT+Q", tmp.c_str());
  auto r = load_settings(tmp);
  CHECK_EQ(r.fps, 30);
  CHECK(!r.replay && !r.replay_mic);
  CHECK_EQ(r.replay_minutes, 10);
  CHECK(r.replay_games.empty() && r.replay_excluded.empty());
  CHECK((r.hotkeys[(int)HotkeyAction::SaveReplay] == Hotkey{MOD_ALT | MOD_SHIFT, VK_F10}));
  DeleteFileW(tmp.c_str());
}

TEST(settings_save_replay_default_yields_to_user_binding) {
  auto tmp = javil_test::tmp_path(L"replay_key.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"keys", L"region", L"ALT+SHIFT+F10", tmp.c_str());
  auto r = load_settings(tmp);
  CHECK((r.hotkeys[(int)HotkeyAction::Region] == Hotkey{MOD_ALT | MOD_SHIFT, VK_F10}));
  CHECK(r.hotkeys[(int)HotkeyAction::SaveReplay].empty());
  WritePrivateProfileStringW(L"keys", L"save_replay", L"ALT+SHIFT+F10", tmp.c_str());  // explicit: kept
  r = load_settings(tmp);
  CHECK((r.hotkeys[(int)HotkeyAction::SaveReplay] == Hotkey{MOD_ALT | MOD_SHIFT, VK_F10}));
  DeleteFileW(tmp.c_str());
}

TEST(settings_mark_default_yields_to_user_binding) {
  auto tmp = javil_test::tmp_path(L"mark_key.ini");
  DeleteFileW(tmp.c_str());
  const Hotkey M{MOD_ALT | MOD_SHIFT, 'M'};
  CHECK(default_settings().hotkeys[(int)HotkeyAction::Mark] == M);
  WritePrivateProfileStringW(L"keys", L"save_replay", L"ALT+SHIFT+M", tmp.c_str());
  auto r = load_settings(tmp);
  CHECK(r.hotkeys[(int)HotkeyAction::SaveReplay] == M);
  CHECK(r.hotkeys[(int)HotkeyAction::Mark].empty());
  WritePrivateProfileStringW(L"keys", L"mark", L"CTRL+M", tmp.c_str());
  CHECK((load_settings(tmp).hotkeys[(int)HotkeyAction::Mark] == Hotkey{MOD_CONTROL, 'M'}));
  DeleteFileW(tmp.c_str());
}

TEST(settings_sounds_migrate_the_old_chime) {
  auto tmp = javil_test::tmp_path(L"chime.ini");
  javil_test::write_file(tmp, L"[general]\nchime=1\nchime_volume=30\n");
  auto r = load_settings(tmp);
  CHECK_EQ(r.sound_record_stop, 30);  // the chime played when a recording was saved ...
  CHECK_EQ(r.sound_replay_saved, 30);  // ... and when a replay was
  CHECK_EQ(r.sound_record_start, 60);
  CHECK_EQ(r.sound_gif, 60);
  javil_test::write_file(tmp, L"[general]\nchime=0\nchime_volume=30\n");
  CHECK_EQ(load_settings(tmp).sound_record_stop, 60);  // it was off: the defaults
  CHECK_EQ(load_settings(tmp).sound_replay_saved, 60);
  javil_test::write_file(tmp, L"[general]\nchime_volume=30\n");
  CHECK_EQ(load_settings(tmp).sound_replay_saved, 60);  // no chime key: the defaults
  javil_test::write_file(tmp, L"[general]\nchime=1\nchime_volume=30\n[sounds]\nrecord_stop=20\n");
  CHECK_EQ(load_settings(tmp).sound_record_stop, 20);  // the new key wins
  // Saving drops the old keys, and the migrated value stays.
  javil_test::write_file(tmp, L"[general]\nchime=1\nchime_volume=30\n");
  auto s = load_settings(tmp);
  CHECK(save_settings(tmp, s));
  wchar_t buf[16] = L"";
  GetPrivateProfileStringW(L"general", L"chime", L"gone", buf, 16, tmp.c_str());
  CHECK(std::wstring(buf) == L"gone");
  CHECK_EQ(load_settings(tmp).sound_record_stop, 30);
  DeleteFileW(tmp.c_str());
}

TEST(settings_reads_one_sound_volume_on_demand) {
  auto tmp = javil_test::tmp_path(L"soundnow.ini");
  javil_test::write_file(tmp, L"[sounds]\nreplay_saved=30\nscreenshot=lots\n");
  CHECK_EQ(read_sound_volume(tmp, kSoundSliderReplaySaved, 60), 30);
  CHECK_EQ(read_sound_volume(tmp, 3, 55), 55);   // unreadable: the fallback
  CHECK_EQ(read_sound_volume(tmp, 0, 60), 60);   // missing
  CHECK_EQ(read_sound_volume(tmp, 9, 7), 7);     // no such slider
  javil_test::write_file(tmp, L"[sounds]\nreplay_saved=0\n");
  CHECK_EQ(read_sound_volume(tmp, kSoundSliderReplaySaved, 60), 0);  // turned off since the replay started
  CHECK_EQ(read_sound_volume(L"X:\\no\\such.ini", 2, 40), 40);
  DeleteFileW(tmp.c_str());
}

TEST(settings_sound_slots_and_steps) {
  Settings s = default_settings();
  for (int i = 0; i < kSoundSliderCount; ++i) sound_slider_volume(s, i) = i * 10;
  CHECK_EQ(s.sound_record_start, 0);
  CHECK_EQ(s.sound_record_stop, 10);
  CHECK_EQ(s.sound_replay_saved, 20);
  CHECK_EQ(s.sound_screenshot, 30);
  CHECK_EQ(s.sound_gif, 40);
  CHECK_EQ(sound_volume_for(s, Sound::GifStart), 40);
  CHECK_EQ(sound_volume_for(s, Sound::GifStop), 40);
  CHECK_EQ(sound_volume_for(s, Sound::RecordStop), 10);
  CHECK(sound_slider_sound(4) == Sound::GifStart);
  CHECK_EQ(clamp_sound_volume(-3), 0);
  CHECK_EQ(clamp_sound_volume(55), 60);
  CHECK_EQ(clamp_sound_volume(999), 100);
}

TEST(settings_replay_camera_and_skip_intro_default_off) {
  const auto s = default_settings();
  CHECK(!s.replay_camera);
  CHECK(!s.skip_intro);
  auto tmp = javil_test::tmp_path(L"replay_cam_old.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"recording", L"fps", L"30", tmp.c_str());
  const auto r = load_settings(tmp);
  CHECK(!r.replay_camera && !r.skip_intro);  // an old ini has neither
  DeleteFileW(tmp.c_str());
}

TEST(settings_keep_copied_shots) {
  const auto tmp = javil_test::tmp_path(L"keep_copied.ini");
  DeleteFileW(tmp.c_str());
  Settings s = default_settings();
  CHECK(!s.keep_copied_shots);  // a copied picture leaves no file unless asked
  CHECK(save_settings(tmp, s) && !load_settings(tmp).keep_copied_shots);
  s.keep_copied_shots = true;
  CHECK(save_settings(tmp, s) && load_settings(tmp).keep_copied_shots);
  DeleteFileW(tmp.c_str());
}

TEST(settings_noise_suppression_round_trip) {
  auto tmp = javil_test::tmp_path(L"noise_suppression_rt.ini");
  DeleteFileW(tmp.c_str());
  Settings s = load_settings(tmp);
  CHECK(!s.noise_suppression);
  s.noise_suppression = true;
  CHECK(save_settings(tmp, s));
  CHECK(load_settings(tmp).noise_suppression);
  s.noise_suppression = false;
  CHECK(save_settings(tmp, s));
  CHECK(!load_settings(tmp).noise_suppression);
  DeleteFileW(tmp.c_str());
}

TEST(settings_separate_tracks_round_trip) {
  auto tmp = javil_test::tmp_path(L"separate_tracks_rt.ini");
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  CHECK(s.separate_tracks);
  CHECK(save_settings(tmp, s));
  wchar_t buf[8] = {};
  GetPrivateProfileStringW(L"audio", L"separate_tracks", L"", buf, 8, tmp.c_str());
  CHECK(std::wstring(buf) == L"1");
  CHECK(load_settings(tmp).separate_tracks);
  s.separate_tracks = false;
  CHECK(save_settings(tmp, s));
  CHECK(!load_settings(tmp).separate_tracks);
  DeleteFileW(tmp.c_str());
}

namespace {
std::wstring ini_value(const std::wstring& p, const wchar_t* section, const wchar_t* key) {
  wchar_t buf[64] = {};
  GetPrivateProfileStringW(section, key, L"(none)", buf, 64, p.c_str());
  return buf;
}
}  // namespace

TEST(settings_refresh_game_lists) {
  auto tmp = javil_test::tmp_path(L"game_lists.ini");
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  s.replay_games = {L"C:\\Games\\a.exe"};
  Settings held = s;
  CHECK(!refresh_game_lists(tmp, held));  // no file says nothing about the lists
  CHECK(held.replay_games == s.replay_games);
  CHECK(save_settings(tmp, s));
  CHECK(!refresh_game_lists(tmp, held));  // the same
  s.replay_games.push_back(L"C:\\Games\\b.exe");
  s.fps = 30;
  CHECK(save_settings(tmp, s));
  CHECK(refresh_game_lists(tmp, held));
  CHECK(held.replay_games == s.replay_games);
  CHECK_EQ(held.fps, default_settings().fps);  // the lists only
  CHECK(!refresh_game_lists(tmp, held));
  s.replay_games.clear();
  s.replay_excluded = {L"C:\\Games\\c.exe"};
  CHECK(save_settings(tmp, s));
  CHECK(refresh_game_lists(tmp, held));
  CHECK(held.replay_games.empty() && held.replay_excluded == s.replay_excluded);
  DeleteFileW(tmp.c_str());
}

TEST(settings_track_layout) {
  auto tmp = javil_test::tmp_path(L"track_layout.ini");
  DeleteFileW(tmp.c_str());
  CHECK(load_settings(tmp).separate_tracks);  // no file
  // Every older version wrote separate_tracks=0, chosen or not.
  WritePrivateProfileStringW(L"audio", L"separate_tracks", L"0", tmp.c_str());
  CHECK(load_settings(tmp).separate_tracks);
  WritePrivateProfileStringW(L"audio", L"track_layout", L"2", tmp.c_str());
  CHECK(!load_settings(tmp).separate_tracks);
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  s.separate_tracks = false;
  CHECK(save_settings(tmp, s));
  CHECK(ini_value(tmp, L"audio", L"track_layout") == L"2");
  CHECK(!load_settings(tmp).separate_tracks);
  DeleteFileW(tmp.c_str());
}

TEST(settings_migrate_track_layout) {
  auto tmp = javil_test::tmp_path(L"track_layout_migrate.ini");
  DeleteFileW(tmp.c_str());
  CHECK(!migrate_track_layout(tmp));
  CHECK(GetFileAttributesW(tmp.c_str()) == INVALID_FILE_ATTRIBUTES);  // still no file: the first run needs that

  auto s = default_settings();
  s.system_sound = true;
  s.fps = 30;
  s.save_dir = L"D:\\Clips \u00e9\u4e2d";
  s.separate_tracks = false;
  CHECK(save_settings(tmp, s));
  WritePrivateProfileStringW(L"audio", L"track_layout", nullptr, tmp.c_str());  // as an older version left it
  WritePrivateProfileStringW(L"other", L"key", L"kept", tmp.c_str());
  CHECK(migrate_track_layout(tmp));
  CHECK(!migrate_track_layout(tmp));  // once
  const Settings r = load_settings(tmp);
  CHECK(r.separate_tracks && r.system_sound && r.fps == 30 && r.save_dir == s.save_dir);
  CHECK(ini_value(tmp, L"other", L"key") == L"kept");
  CHECK(ini_value(tmp, L"audio", L"tracks_notice") == L"1");
  CHECK(tracks_notice_waits(tmp));
  // Turned off afterwards it stays off, and a save keeps the notice.
  s.separate_tracks = false;
  CHECK(save_settings(tmp, s));
  CHECK(!migrate_track_layout(tmp));
  CHECK(!load_settings(tmp).separate_tracks);
  CHECK(tracks_notice_waits(tmp));
  clear_tracks_notice(tmp);
  CHECK(!tracks_notice_waits(tmp));
  CHECK(ini_value(tmp, L"audio", L"tracks_notice") == L"(none)");
  DeleteFileW(tmp.c_str());

  // A file from before SEPARATE TRACKS.
  WritePrivateProfileStringW(L"audio", L"system", L"1", tmp.c_str());
  CHECK(migrate_track_layout(tmp));
  CHECK(load_settings(tmp).separate_tracks);
  DeleteFileW(tmp.c_str());

  // A file this version makes is not an older one, whatever is written to it first.
  CHECK(ensure_settings_file(tmp));
  CHECK(!migrate_track_layout(tmp));
  DeleteFileW(tmp.c_str());
}

TEST(settings_replay_camera_and_skip_intro_round_trip) {
  auto tmp = javil_test::tmp_path(L"replay_cam_rt.ini");
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  s.replay_camera = true;
  s.skip_intro = true;
  CHECK(save_settings(tmp, s));
  wchar_t buf[8] = {};
  GetPrivateProfileStringW(L"replay", L"camera", L"", buf, 8, tmp.c_str());
  CHECK(std::wstring(buf) == L"1");
  GetPrivateProfileStringW(L"general", L"skip_intro", L"", buf, 8, tmp.c_str());
  CHECK(std::wstring(buf) == L"1");
  auto r = load_settings(tmp);
  CHECK(r.replay_camera && r.skip_intro);
  s.replay_camera = false;
  s.skip_intro = false;
  CHECK(save_settings(tmp, s));
  r = load_settings(tmp);
  CHECK(!r.replay_camera && !r.skip_intro);
  DeleteFileW(tmp.c_str());
}

TEST(settings_app_exes_default_is_recorded_window) {
  CHECK((default_settings().app_exes == std::vector<std::wstring>{kRecordedWindowApp}));
  CHECK((load_settings(L"C:\\nope\\x.ini").app_exes == std::vector<std::wstring>{kRecordedWindowApp}));
}

TEST(settings_app_exe_migrates_to_one_entry) {
  auto tmp = javil_test::tmp_path(L"appmig.ini");
  javil_test::write_file(tmp, L"[audio]\napplication=1\napp_exe=Spotify.EXE\n");
  auto r = load_settings(tmp);
  CHECK((r.app_exes == std::vector<std::wstring>{L"spotify.exe"}));
  CHECK(r.app_sound);
  javil_test::write_file(tmp, L"[audio]\napplication=1\napp_exe=\n");  // the old "recorded window's app"
  r = load_settings(tmp);
  CHECK((r.app_exes == std::vector<std::wstring>{kRecordedWindowApp}));
  javil_test::write_file(tmp, L"[audio]\napplication=1\n");  // neither key
  CHECK((load_settings(tmp).app_exes == std::vector<std::wstring>{kRecordedWindowApp}));
  DeleteFileW(tmp.c_str());
}

TEST(settings_app_exes_new_key_wins_and_old_key_is_dropped) {
  auto tmp = javil_test::tmp_path(L"appnew.ini");
  javil_test::write_file(tmp, L"[audio]\napplication=1\napp_exe=old.exe\napp_exes=A.exe|b.exe\n");
  auto r = load_settings(tmp);
  CHECK((r.app_exes == std::vector<std::wstring>{L"a.exe", L"b.exe"}));
  CHECK(save_settings(tmp, r));
  wchar_t buf[64] = {};
  GetPrivateProfileStringW(L"audio", L"app_exe", L"gone", buf, 64, tmp.c_str());
  CHECK(std::wstring(buf) == L"gone");
  DeleteFileW(tmp.c_str());
}

TEST(settings_app_exes_cleaned_on_load) {
  auto tmp = javil_test::tmp_path(L"appclean.ini");
  javil_test::write_file(tmp, L"[audio]\napplication=1\napp_exes=A.exe||a.exe|bad\\path.exe|x?.exe|*|B.EXE|*\n");
  auto r = load_settings(tmp);
  CHECK((r.app_exes == std::vector<std::wstring>{L"a.exe", kRecordedWindowApp, L"b.exe"}));
  std::wstring many = L"[audio]\napplication=1\napp_exes=";
  for (int i = 0; i < 12; ++i) many += L"p" + std::to_wstring(i) + L".exe|";
  javil_test::write_file(tmp, many + L"\n");
  r = load_settings(tmp);
  CHECK_EQ(r.app_exes.size(), kMaxAppExes);
  CHECK(r.app_exes.back() == L"p7.exe");
  DeleteFileW(tmp.c_str());
}

TEST(settings_app_exes_empty_list_turns_app_sound_off) {
  auto tmp = javil_test::tmp_path(L"appempty.ini");
  javil_test::write_file(tmp, L"[audio]\napplication=1\napp_exes=\n");
  auto r = load_settings(tmp);
  CHECK(r.app_exes.empty());
  CHECK(!r.app_sound);
  auto s = default_settings();
  s.app_exes.clear();
  set_app_sound(s, true);  // ticking APPLICATION SOUND again brings the default choice back
  CHECK(s.app_sound);
  CHECK((s.app_exes == std::vector<std::wstring>{kRecordedWindowApp}));
  DeleteFileW(tmp.c_str());
}

TEST(clean_app_exes_rules) {
  CHECK((clean_app_exes({L" Foo.exe ", L"FOO.EXE", L"", L"a/b.exe", L"c:d.exe", L"q\"r.exe", L"*"}) ==
         std::vector<std::wstring>{L"foo.exe", kRecordedWindowApp}));
  CHECK(clean_app_exes({}).empty());
}

TEST(settings_replay_mode_round_trip) {
  auto tmp = javil_test::tmp_path(L"replay_mode_rt.ini");
  DeleteFileW(tmp.c_str());
  auto s = default_settings();
  CHECK(s.replay_mode == ReplayMode::Games);
  struct Case { ReplayMode m; const wchar_t* mode; const wchar_t* desktop; };
  const Case cases[] = {{ReplayMode::Auto, L"auto", L"1"},
                        {ReplayMode::Desktop, L"desktop", L"1"},
                        {ReplayMode::Games, L"games", L"0"}};
  for (const Case& c : cases) {
    s.replay_mode = c.m;
    CHECK(save_settings(tmp, s));
    wchar_t buf[16] = {};
    GetPrivateProfileStringW(L"replay", L"mode", L"", buf, 16, tmp.c_str());
    CHECK(std::wstring(buf) == c.mode);
    GetPrivateProfileStringW(L"replay", L"desktop", L"", buf, 16, tmp.c_str());
    CHECK(std::wstring(buf) == c.desktop);
    CHECK(load_settings(tmp).replay_mode == c.m);
  }
  DeleteFileW(tmp.c_str());
}

TEST(settings_replay_mode_reads_1_9_desktop) {
  auto tmp = javil_test::tmp_path(L"replay_mode_19.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"desktop", L"1", tmp.c_str());
  CHECK(load_settings(tmp).replay_mode == ReplayMode::Desktop);
  WritePrivateProfileStringW(L"replay", L"desktop", L"0", tmp.c_str());
  CHECK(load_settings(tmp).replay_mode == ReplayMode::Games);
  WritePrivateProfileStringW(L"replay", L"mode", L"bogus", tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"desktop", L"1", tmp.c_str());
  CHECK(load_settings(tmp).replay_mode == ReplayMode::Games);
  DeleteFileW(tmp.c_str());
}

TEST(settings_replay_mode_key_wins_over_desktop) {
  auto tmp = javil_test::tmp_path(L"replay_mode_wins.ini");
  DeleteFileW(tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"mode", L"games", tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"desktop", L"1", tmp.c_str());
  CHECK(load_settings(tmp).replay_mode == ReplayMode::Games);
  WritePrivateProfileStringW(L"replay", L"mode", L"auto", tmp.c_str());
  WritePrivateProfileStringW(L"replay", L"desktop", L"0", tmp.c_str());
  CHECK(load_settings(tmp).replay_mode == ReplayMode::Auto);
  DeleteFileW(tmp.c_str());
}

TEST(replay_mode_helpers) {
  CHECK(!replay_films_screen(ReplayMode::Games));
  CHECK(replay_films_screen(ReplayMode::Desktop));
  CHECK(replay_films_screen(ReplayMode::Auto));
  CHECK(replay_follows_games(ReplayMode::Games));
  CHECK(!replay_follows_games(ReplayMode::Desktop));
  CHECK(replay_follows_games(ReplayMode::Auto));
}
