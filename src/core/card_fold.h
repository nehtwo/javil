#pragma once
// Which Settings cards are open. A set of card bits (bit i = card i, in window order); the ini keeps it as
// [settings_ui] open = recording,audio.
#include <cstdint>
#include <string>
#include <string_view>

namespace javil {

inline constexpr int kCardCount = 7;
enum SettingsCardId : int { kCardRecording, kCardAudio, kCardCamera, kCardReplay, kCardKeybinds, kCardGeneral, kCardSounds };

inline constexpr uint32_t card_bit(int card) { return 1u << card; }
inline constexpr uint32_t kAllCardsOpen = (1u << kCardCount) - 1;
inline constexpr uint32_t kDefaultOpenCards = (1u << kCardRecording) | (1u << kCardAudio);

// The ini name of a card: "recording", "audio", "camera", "replay", "keybinds", "general", "sounds".
std::wstring_view card_key(int card);
// A comma separated list of card names (spaces and case ignored; unknown names skipped) as a mask.
uint32_t parse_open_cards(std::wstring_view list);
// The names of the open cards in window order, comma separated ("" when all are folded).
std::wstring format_open_cards(uint32_t mask);

// [settings_ui] open in the ini at `path`. A missing file or key gives the default; an empty value, all folded.
uint32_t load_open_cards(const std::wstring& path);
// Writes that one key only (never the other settings, never the tray's reload message).
bool save_open_cards(const std::wstring& path, uint32_t mask);

}  // namespace javil
