#include "core/settings_model.h"

#include <algorithm>
#include <cwctype>

#include "core/ipc.h"

namespace javil {

RebindVerdict decide_rebind(const std::array<Hotkey, kHotkeyActionCount>& keys, HotkeyAction self, Hotkey h,
                            const std::function<std::optional<LRESULT>()>& ask_tray) {
  if (h.empty()) return {true, L""};
  if (auto other = find_conflict(keys, self, h)) {
    return {false, L"ALREADY USED BY " + std::wstring(action_label(*other)) + L"."};
  }
  const std::optional<LRESULT> reply = ask_tray();
  if (!reply) return {true, L"JAVIL IS NOT RUNNING. KEY SAVED, ACTIVE ON NEXT START."};
  switch (*reply) {
    case kTryHotkeyOk: return {true, L""};
    case kTryHotkeyInUse: return {false, L"IN USE BY ANOTHER APP. PICK ANOTHER."};
    case kTryHotkeyNotAllowed: return {false, L"THAT KEY CAN'T BE A HOTKEY. PICK ANOTHER."};
  }
  return {false, L"JAVIL DID NOT ANSWER. KEY NOT SAVED. TRY AGAIN."};
}

uint32_t keys_not_held(const std::array<Hotkey, kHotkeyActionCount>& keys, LRESULT reply, bool replay_on) {
  if (!(reply & kQueryHeldValid)) return 0;
  uint32_t out = 0;
  for (int i = 0; i < static_cast<int>(HotkeyAction::Stop); ++i) {
    if (i == static_cast<int>(HotkeyAction::SaveReplay) && !replay_on) continue;
    if (!keys[size_t(i)].empty() && !(reply & (LRESULT(1) << i))) out |= 1u << i;
  }
  return out;
}

std::wstring keys_in_use_message(uint32_t not_held) {
  int count = 0, first = -1;
  for (int i = 0; i < kHotkeyActionCount; ++i)
    if (not_held & (1u << i)) {
      if (first < 0) first = i;
      ++count;
    }
  if (count == 0) return {};
  if (count > 1) return std::to_wstring(count) + L" KEYS IN USE BY ANOTHER APP. PICK OTHERS.";
  std::wstring m = std::wstring(action_label(HotkeyAction(first))) + L": IN USE BY ANOTHER APP.";
  constexpr std::wstring_view kAdvice = L" PICK ANOTHER.";
  if (m.size() + kAdvice.size() <= kKeyMessageChars) m += kAdvice;
  return m;
}

std::vector<int> fps_radio_values(const std::vector<int>& choices, int saved) {
  std::vector<int> v = choices;
  if (std::find(v.begin(), v.end(), saved) == v.end()) {
    v.push_back(saved);
    std::sort(v.begin(), v.end());
  }
  return v;
}

std::wstring elide_left(const std::wstring& s, size_t max_chars) {
  if (s.size() <= max_chars) return s;
  if (max_chars <= 3) return std::wstring(max_chars, L'.');
  std::wstring tail = s.substr(s.size() - (max_chars - 3));
  const size_t sep = tail.find(L'\\');
  if (sep != std::wstring::npos && sep + 1 < tail.size()) tail.erase(0, sep);
  return L"..." + tail;
}

std::wstring app_choice_label(const std::wstring& exe, size_t max_chars) {
  if (exe.empty()) return kRecordedWindowsApp;
  if (exe.size() <= max_chars || max_chars <= 3) return exe;
  return exe.substr(0, max_chars - 3) + L"...";
}

std::wstring device_label(const std::wstring& name, size_t max_chars) {
  std::wstring up = name;
  for (wchar_t& c : up) c = wchar_t(std::towupper(c));
  if (up.size() <= max_chars) return up;
  if (max_chars <= 3) return std::wstring(max_chars, L'.');
  up.resize(max_chars - 3);
  while (!up.empty() && up.back() == L' ') up.pop_back();
  return up + L"...";
}

std::vector<std::wstring> app_picker_rows(const std::vector<std::wstring>& apps) {
  std::vector<std::wstring> rows{kRecordedWindowsApp};
  rows.insert(rows.end(), apps.begin(), apps.end());
  return rows;
}

int app_picker_selected(const std::vector<std::wstring>& apps, const std::wstring& exe) {
  if (exe.empty()) return 0;
  auto it = std::find(apps.begin(), apps.end(), exe);
  return it == apps.end() ? -1 : int(it - apps.begin()) + 1;
}

std::wstring app_picker_choice(const std::vector<std::wstring>& apps, int row) {
  if (row <= 0 || row > int(apps.size())) return L"";
  return apps[size_t(row - 1)];
}

std::vector<std::wstring> normalize_exe_names(const std::vector<std::wstring>& paths) {
  std::vector<std::wstring> names;
  for (const std::wstring& p : paths) {
    const size_t slash = p.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? p : p.substr(slash + 1);
    if (name.empty()) continue;
    CharLowerBuffW(name.data(), DWORD(name.size()));
    if (name == L"javil.exe") continue;
    names.push_back(std::move(name));
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  return names;
}

namespace {
struct ResEntry {
  ResolutionCap cap;
  const wchar_t* label;
};
constexpr ResEntry kRes[kResolutionCount] = {{ResolutionCap::Original, L"ORIGINAL"}, {ResolutionCap::P2160, L"2160"},
                                             {ResolutionCap::P1440, L"1440"},        {ResolutionCap::P1080, L"1080"},
                                             {ResolutionCap::P720, L"720"},          {ResolutionCap::P480, L"480"}};
}  // namespace

ResolutionCap resolution_at(int i) { return kRes[std::clamp(i, 0, kResolutionCount - 1)].cap; }

int resolution_index(ResolutionCap cap) {
  for (int i = 0; i < kResolutionCount; ++i)
    if (kRes[i].cap == cap) return i;
  return 0;
}

std::wstring_view resolution_label(ResolutionCap cap) { return kRes[resolution_index(cap)].label; }

std::wstring_view encoder_label(VideoEncoder e) {
  return e == VideoEncoder::Cpu ? L"CPU (SOFTWARE)" : L"GPU (HARDWARE)";
}

std::wstring_view quality_label(Quality q) {
  switch (q) {
    case Quality::High: return L"HIGH";
    case Quality::Max: return L"MAX";
    default: return L"STANDARD";
  }
}

}  // namespace javil
