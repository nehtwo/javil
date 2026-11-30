#pragma once
#include <windows.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace javil {

// mods use MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN.
struct Hotkey {
  UINT mods = 0;
  UINT vk = 0;
  bool empty() const { return vk == 0; }
  bool operator==(const Hotkey&) const = default;
};

enum class HotkeyAction { Region, DesktopRegion, Window, FullScreen, Stop };
constexpr int kHotkeyActionCount = 5;

std::wstring_view action_label(HotkeyAction a);

// Order CTRL+ALT+SHIFT+WIN+KEY; an empty hotkey is "NONE".
std::wstring hotkey_to_string(Hotkey h);
// Case-insensitive; "NONE" gives an empty Hotkey; unknown text gives nullopt.
std::optional<Hotkey> hotkey_from_string(std::wstring_view s);

// Shift, Ctrl, Alt or Win (either side).
bool is_modifier_vk(UINT vk);

// Not a modifier key, not Escape, not exactly Alt+F4, and (has a modifier or is PrintScreen).
bool hotkey_is_allowed(Hotkey h);

// The other action already bound to `h`, if any. An empty `h` never conflicts.
std::optional<HotkeyAction> find_conflict(const std::array<Hotkey, kHotkeyActionCount>& keys, HotkeyAction self,
                                          Hotkey h);

}  // namespace javil
