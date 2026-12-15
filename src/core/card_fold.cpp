#include "core/card_fold.h"

#include <windows.h>

#include <cwctype>

#include "core/settings.h"

namespace javil {
namespace {
constexpr const wchar_t* kKeys[kCardCount] = {L"recording", L"audio", L"camera", L"replay", L"keybinds", L"general", L"sounds"};
constexpr const wchar_t* kSection = L"settings_ui";
constexpr const wchar_t* kKey = L"open";
}  // namespace

std::wstring_view card_key(int card) { return card >= 0 && card < kCardCount ? kKeys[card] : L""; }

uint32_t parse_open_cards(std::wstring_view list) {
  uint32_t mask = 0;
  size_t i = 0;
  while (i <= list.size()) {
    size_t j = list.find(L',', i);
    if (j == std::wstring_view::npos) j = list.size();
    std::wstring name;
    for (wchar_t c : list.substr(i, j - i))
      if (!std::iswspace(c)) name += wchar_t(std::towlower(c));
    for (int k = 0; k < kCardCount; ++k)
      if (name == kKeys[k]) mask |= card_bit(k);
    i = j + 1;
  }
  return mask;
}

std::wstring format_open_cards(uint32_t mask) {
  std::wstring out;
  for (int k = 0; k < kCardCount; ++k) {
    if (!(mask & card_bit(k))) continue;
    if (!out.empty()) out += L',';
    out += kKeys[k];
  }
  return out;
}

uint32_t load_open_cards(const std::wstring& path) {
  static constexpr wchar_t kMissing[] = L"\x01<missing>\x01";
  wchar_t buf[256];
  const DWORD n = GetPrivateProfileStringW(kSection, kKey, kMissing, buf, 256, path.c_str());
  const std::wstring v(buf, n);
  if (v == kMissing) return kDefaultOpenCards;
  return parse_open_cards(v);
}

bool save_open_cards(const std::wstring& path, uint32_t mask) {
  if (!ensure_settings_file(path)) return false;
  return WritePrivateProfileStringW(kSection, kKey, format_open_cards(mask & kAllCardsOpen).c_str(), path.c_str()) != 0;
}

}  // namespace javil
