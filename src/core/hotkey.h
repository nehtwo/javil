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

// Every action before Stop is bound all the time; Stop and Draw only while a recorder runs.
enum class HotkeyAction { Region, DesktopRegion, Window, FullScreen, Screenshot, Gif, SaveReplay, Stop, Draw, Mark };
constexpr int kHotkeyActionCount = 10;

std::wstring_view action_label(HotkeyAction a);

// Order CTRL+ALT+SHIFT+WIN+KEY; an empty hotkey is "NONE".
std::wstring hotkey_to_string(Hotkey h);
// The mixed-case form for notifications, e.g. "Alt+Shift+R", "Ctrl+PrintScreen"; an empty hotkey is "None".
std::wstring hotkey_display(Hotkey h);
// Keys another program holds, so javil only catches them with its keyboard listener, which Windows keeps from
// seeing keys typed into a program run as administrator. `taken` and `warned` are masks of HotkeyAction indexes.
// A warning when `taken` holds a key not in `warned` (then it names every taken key), else nothing.
struct KeyWarning {
  std::wstring title, body;  // the balloon (body at most 255 characters)
  std::wstring log;          // the javil.log line
};
std::optional<KeyWarning> taken_keys_warning(uint32_t taken, uint32_t warned,
                                             const std::array<Hotkey, kHotkeyActionCount>& keys);
// Case-insensitive; "NONE" gives an empty Hotkey; unknown text gives nullopt.
std::optional<Hotkey> hotkey_from_string(std::wstring_view s);

// Shift, Ctrl, Alt or Win (either side).
bool is_modifier_vk(UINT vk);

// Any key but a modifier key and exactly Alt+F4; a single key without a modifier is fine.
bool hotkey_is_allowed(Hotkey h);

// The other action already bound to `h`, if any. An empty `h` never conflicts.
std::optional<HotkeyAction> find_conflict(const std::array<Hotkey, kHotkeyActionCount>& keys, HotkeyAction self,
                                          Hotkey h);

}  // namespace javil
