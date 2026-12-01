#include "tray/tray_app.h"

namespace javil {

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kValueName[] = L"javil";

void write_run_value(HKEY key) {
  std::wstring value = L"\"" + own_exe_path() + L"\" --autostart";  // no intro at sign-in
  RegSetValueExW(key, kValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                 static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

}  // namespace

void sync_autostart(bool enabled) {
  HKEY key;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
  if (enabled) {
    write_run_value(key);
  } else {
    RegDeleteValueW(key, kValueName);
  }
  RegCloseKey(key);
}

void refresh_autostart() {
  HKEY key;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
  if (RegQueryValueExW(key, kValueName, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) write_run_value(key);
  RegCloseKey(key);
}

}  // namespace javil
