#include "core/hotkey.h"

#include <cwchar>
#include <cwctype>
#include <vector>

namespace javil {
namespace {

struct KeyName {
  UINT vk;
  std::wstring name;
};

const std::vector<KeyName>& key_names() {
  static const std::vector<KeyName> table = [] {
    std::vector<KeyName> t;
    for (wchar_t c = L'A'; c <= L'Z'; ++c) t.push_back({(UINT)c, std::wstring(1, c)});
    for (wchar_t c = L'0'; c <= L'9'; ++c) t.push_back({(UINT)c, std::wstring(1, c)});
    for (int i = 1; i <= 24; ++i) t.push_back({(UINT)(VK_F1 + i - 1), L"F" + std::to_wstring(i)});
    for (int i = 0; i <= 9; ++i) t.push_back({(UINT)(VK_NUMPAD0 + i), L"NUM" + std::to_wstring(i)});
    t.push_back({VK_SNAPSHOT, L"PRTSC"});
    t.push_back({VK_SPACE, L"SPACE"});
    t.push_back({VK_INSERT, L"INSERT"});
    t.push_back({VK_DELETE, L"DELETE"});
    t.push_back({VK_HOME, L"HOME"});
    t.push_back({VK_END, L"END"});
    t.push_back({VK_PRIOR, L"PGUP"});
    t.push_back({VK_NEXT, L"PGDN"});
    t.push_back({VK_UP, L"UP"});
    t.push_back({VK_DOWN, L"DOWN"});
    t.push_back({VK_LEFT, L"LEFT"});
    t.push_back({VK_RIGHT, L"RIGHT"});
    t.push_back({VK_PAUSE, L"PAUSE"});
    t.push_back({VK_TAB, L"TAB"});
    t.push_back({VK_RETURN, L"ENTER"});
    t.push_back({VK_CAPITAL, L"CAPSLOCK"});
    t.push_back({VK_SCROLL, L"SCROLLLOCK"});
    t.push_back({VK_NUMLOCK, L"NUMLOCK"});
    t.push_back({VK_APPS, L"MENU"});
    // Numpad operators. '+' separates modifiers, so the add key is spelled out.
    t.push_back({VK_MULTIPLY, L"NUM*"});
    t.push_back({VK_ADD, L"NUMPLUS"});
    t.push_back({VK_SUBTRACT, L"NUM-"});
    t.push_back({VK_DECIMAL, L"NUM."});
    t.push_back({VK_DIVIDE, L"NUM/"});
    // Punctuation, named by the US layout's unshifted character (other layouts print another one on the key).
    t.push_back({VK_OEM_1, L";"});
    t.push_back({VK_OEM_PLUS, L"="});
    t.push_back({VK_OEM_COMMA, L","});
    t.push_back({VK_OEM_MINUS, L"-"});
    t.push_back({VK_OEM_PERIOD, L"."});
    t.push_back({VK_OEM_2, L"/"});
    t.push_back({VK_OEM_3, L"`"});
    t.push_back({VK_OEM_4, L"["});
    t.push_back({VK_OEM_5, L"\\"});
    t.push_back({VK_OEM_6, L"]"});
    t.push_back({VK_OEM_7, L"'"});
    return t;
  }();
  return table;
}

// "VK_" and 1 or 2 hex digits naming a key 1..FE: what hotkey_to_string writes for a key with no name.
std::optional<UINT> vk_from_hex(const std::wstring& tok) {
  if (!tok.starts_with(L"VK_") || tok.size() < 4 || tok.size() > 5) return std::nullopt;
  UINT vk = 0;
  for (size_t i = 3; i < tok.size(); ++i) {
    const wchar_t c = tok[i];
    const int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
    if (d < 0) return std::nullopt;
    vk = vk * 16 + UINT(d);
  }
  if (vk == 0 || vk > 0xFE) return std::nullopt;
  return vk;
}

std::wstring upper(std::wstring_view s) {
  std::wstring r(s);
  for (auto& c : r) {
    if (c >= L'a' && c <= L'z') c = (wchar_t)(c - L'a' + L'A');
  }
  return r;
}

}  // namespace

std::optional<KeyWarning> taken_keys_warning(uint32_t taken, uint32_t warned,
                                             const std::array<Hotkey, kHotkeyActionCount>& keys) {
  if (!(taken & ~warned)) return std::nullopt;
  KeyWarning w;
  std::vector<std::wstring> names;
  w.log = L"keys: in use by another program:";
  for (int i = 0; i < kHotkeyActionCount; ++i) {
    if (!(taken & (1u << i))) continue;
    std::wstring label(action_label(HotkeyAction(i)));
    for (wchar_t& c : label) c = wchar_t(towlower(c));
    names.push_back(hotkey_display(keys[size_t(i)]) + L" (" + label + L")");
    w.log += (names.size() > 1 ? L", " : L" ") + std::wstring(action_label(HotkeyAction(i))) + L" = " +
             hotkey_to_string(keys[size_t(i)]);
  }
  const bool one = names.size() == 1;
  w.title = one ? L"KEY IN USE BY ANOTHER PROGRAM" : L"KEYS IN USE BY ANOTHER PROGRAM";
  constexpr std::wstring_view kTail =
      L" may not work in games or programs run as administrator. Pick an Alt+Shift key in Settings.";
  // As many names as fit in a balloon, then "and N more".
  std::wstring list;
  size_t n = 0;
  for (; n < names.size(); ++n) {
    const std::wstring more = n + 1 < names.size() ? L" and " + std::to_wstring(names.size() - n - 1) + L" more" : L"";
    if (n > 0 && list.size() + 2 + names[n].size() + more.size() + kTail.size() > 255) break;
    list += (n ? L", " : L"") + names[n];
  }
  if (n < names.size()) list += L" and " + std::to_wstring(names.size() - n) + L" more";
  w.body = list + std::wstring(kTail);
  if (w.body.size() > 255) w.body.resize(255);
  return w;
}

std::wstring_view action_label(HotkeyAction a) {
  switch (a) {
    case HotkeyAction::Region: return L"RECORD REGION";
    case HotkeyAction::DesktopRegion: return L"RECORD DESKTOP REGION";
    case HotkeyAction::Window: return L"RECORD WINDOW";
    case HotkeyAction::FullScreen: return L"RECORD FULL SCREEN";
    case HotkeyAction::Screenshot: return L"TAKE SCREENSHOT";
    case HotkeyAction::Gif: return L"RECORD GIF";
    case HotkeyAction::SaveReplay: return L"SAVE REPLAY";
    case HotkeyAction::Stop: return L"STOP RECORDING";
    case HotkeyAction::Draw: return L"DRAW ON SCREEN";
    case HotkeyAction::Mark: return L"MARK A MOMENT";
  }
  return L"";
}

std::wstring hotkey_to_string(Hotkey h) {
  if (h.empty()) return L"NONE";
  std::wstring s;
  if (h.mods & MOD_CONTROL) s += L"CTRL+";
  if (h.mods & MOD_ALT) s += L"ALT+";
  if (h.mods & MOD_SHIFT) s += L"SHIFT+";
  if (h.mods & MOD_WIN) s += L"WIN+";
  for (const auto& k : key_names()) {
    if (k.vk == h.vk) return s + k.name;
  }
  wchar_t buf[16];
  std::swprintf(buf, 16, L"VK_%X", h.vk);
  return s + buf;
}

std::wstring hotkey_display(Hotkey h) {
  if (h.empty()) return L"None";
  std::wstring s;
  if (h.mods & MOD_CONTROL) s += L"Ctrl+";
  if (h.mods & MOD_ALT) s += L"Alt+";
  if (h.mods & MOD_SHIFT) s += L"Shift+";
  if (h.mods & MOD_WIN) s += L"Win+";
  std::wstring key = hotkey_to_string(Hotkey{0, h.vk});
  if (key == L"PRTSC") return s + L"PrintScreen";
  if (key == L"PGUP") return s + L"PgUp";
  if (key == L"PGDN") return s + L"PgDn";
  if (key == L"CAPSLOCK") return s + L"CapsLock";
  if (key == L"SCROLLLOCK") return s + L"ScrollLock";
  if (key == L"NUMLOCK") return s + L"NumLock";
  if (key == L"NUMPLUS") return s + L"Num+";
  if (key.size() > 1 && !key.starts_with(L"VK_")) {  // SPACE -> Space, NUM5 -> Num5; F12 stays
    for (size_t i = 1; i < key.size(); ++i)
      if (key[i] >= L'A' && key[i] <= L'Z') key[i] = wchar_t(key[i] - L'A' + L'a');
  }
  return s + key;
}

std::optional<Hotkey> hotkey_from_string(std::wstring_view text) {
  const std::wstring s = upper(text);
  if (s == L"NONE") return Hotkey{};
  Hotkey h;
  size_t pos = 0;
  while (true) {
    const size_t plus = s.find(L'+', pos);
    const bool last = plus == std::wstring::npos;
    const std::wstring tok = s.substr(pos, last ? std::wstring::npos : plus - pos);
    if (tok.empty()) return std::nullopt;
    if (last) {
      for (const auto& k : key_names()) {
        if (k.name == tok) {
          h.vk = k.vk;
          return h;
        }
      }
      const auto vk = vk_from_hex(tok);
      if (!vk) return std::nullopt;
      h.vk = *vk;
      return h;
    }
    if (tok == L"CTRL") h.mods |= MOD_CONTROL;
    else if (tok == L"ALT") h.mods |= MOD_ALT;
    else if (tok == L"SHIFT") h.mods |= MOD_SHIFT;
    else if (tok == L"WIN") h.mods |= MOD_WIN;
    else return std::nullopt;
    pos = plus + 1;
  }
}

bool is_modifier_vk(UINT vk) {
  switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
      return true;
    default:
      return false;
  }
}

bool hotkey_is_allowed(Hotkey h) {
  if (h.empty() || is_modifier_vk(h.vk)) return false;
  return !(h.mods == MOD_ALT && h.vk == VK_F4);  // Alt+F4 closes windows
}

std::optional<HotkeyAction> find_conflict(const std::array<Hotkey, kHotkeyActionCount>& keys, HotkeyAction self,
                                          Hotkey h) {
  if (h.empty()) return std::nullopt;
  for (int i = 0; i < kHotkeyActionCount; ++i) {
    if (i != (int)self && keys[(size_t)i] == h) return (HotkeyAction)i;
  }
  return std::nullopt;
}

}  // namespace javil
