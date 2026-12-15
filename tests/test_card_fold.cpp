#include "check.h"
#include "core/card_fold.h"
#include "core/settings.h"

using namespace javil;

TEST(card_fold_keys_and_default) {
  CHECK(card_key(kCardRecording) == L"recording");
  CHECK(card_key(kCardKeybinds) == L"keybinds");
  CHECK(card_key(kCardSounds) == L"sounds");
  CHECK(card_key(-1).empty() && card_key(kCardCount).empty());
  CHECK_EQ(kDefaultOpenCards, card_bit(kCardRecording) | card_bit(kCardAudio));
  CHECK_EQ(kAllCardsOpen, 127u);
}

TEST(card_fold_parse_and_format) {
  CHECK_EQ(parse_open_cards(L"recording,audio"), kDefaultOpenCards);
  CHECK_EQ(parse_open_cards(L" Audio , SOUNDS "), card_bit(kCardAudio) | card_bit(kCardSounds));
  CHECK_EQ(parse_open_cards(L"audio,banana,,camera"), card_bit(kCardAudio) | card_bit(kCardCamera));  // unknown ignored
  CHECK_EQ(parse_open_cards(L""), 0u);
  CHECK_EQ(parse_open_cards(L"nothing"), 0u);
  CHECK(format_open_cards(0).empty());
  CHECK(format_open_cards(kDefaultOpenCards) == L"recording,audio");
  CHECK(format_open_cards(kAllCardsOpen) == L"recording,audio,camera,replay,keybinds,general,sounds");
  for (uint32_t m = 0; m <= kAllCardsOpen; ++m) CHECK_EQ(parse_open_cards(format_open_cards(m)), m);
}

TEST(card_fold_ini_round_trip) {
  const auto tmp = javil_test::tmp_path(L"fold.ini");
  DeleteFileW(tmp.c_str());
  CHECK_EQ(load_open_cards(tmp), kDefaultOpenCards);  // no file
  CHECK(save_open_cards(tmp, card_bit(kCardCamera) | card_bit(kCardSounds)));
  CHECK_EQ(load_open_cards(tmp), card_bit(kCardCamera) | card_bit(kCardSounds));
  CHECK(save_open_cards(tmp, 0));  // all folded is remembered, not read as "missing"
  CHECK_EQ(load_open_cards(tmp), 0u);
  WritePrivateProfileStringW(L"settings_ui", L"open", L"general,junk", tmp.c_str());
  CHECK_EQ(load_open_cards(tmp), card_bit(kCardGeneral));
  WritePrivateProfileStringW(L"settings_ui", L"open", nullptr, tmp.c_str());
  CHECK_EQ(load_open_cards(tmp), kDefaultOpenCards);  // key removed
  DeleteFileW(tmp.c_str());
}

TEST(card_fold_does_not_touch_other_settings) {
  const auto tmp = javil_test::tmp_path(L"fold2.ini");
  DeleteFileW(tmp.c_str());
  Settings s = default_settings();
  s.fps = 30;
  s.theme = ThemeId::Monochrome;
  CHECK(save_settings(tmp, s));
  CHECK(save_open_cards(tmp, card_bit(kCardReplay)));
  CHECK_EQ(load_settings(tmp).fps, 30);
  CHECK(save_settings(tmp, s));  // a settings save keeps the fold state
  CHECK_EQ(load_open_cards(tmp), card_bit(kCardReplay));
  // A fold write on a new file leaves a UTF-16LE file, like save_settings.
  const auto fresh = javil_test::tmp_path(L"fold3.ini");
  CHECK(save_open_cards(fresh, kAllCardsOpen));
  CHECK(save_settings(fresh, s));
  CHECK_EQ(load_settings(fresh).fps, 30);
  DeleteFileW(tmp.c_str());
  DeleteFileW(fresh.c_str());
}
