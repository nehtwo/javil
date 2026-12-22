#include <cmath>
#include <vector>

#include "check.h"
#include "core/mic_meter.h"
#include "core/settings_layout.h"

using namespace javil;

TEST(mic_meter_peak) {
  const std::vector<float> s{0.1f, -0.5f, 0.2f, 0.0f};
  CHECK(peak_of(s.data(), s.size()) == 0.5f);
  CHECK(peak_of(nullptr, 0) == 0.0f);
}

TEST(mic_meter_position_is_decibels) {
  CHECK(meter_position(1.0f) == 1.0f);
  CHECK(meter_position(2.0f) == 1.0f);   // clipped input stays at the top
  CHECK(meter_position(0.001f) == 0.0f);  // -60 dB: the bottom
  CHECK(meter_position(0.0f) == 0.0f);
  CHECK(std::abs(meter_position(0.1f) - 2.0f / 3.0f) < 0.001f);  // -20 dB
  CHECK(meter_position(0.5f) > meter_position(0.25f));
}

TEST(mic_meter_rises_at_once_and_falls_smoothly) {
  CHECK(meter_fall(0.2f, 0.9f, 0.033f) == 0.9f);
  const float down = meter_fall(0.9f, 0.0f, 0.1f);
  CHECK(down < 0.9f && down > 0.5f);  // falls, but not all the way in a tenth of a second
  CHECK(meter_fall(0.9f, 0.85f, 1.0f) == 0.85f);  // never below what the mic hears
  CHECK(meter_fall(0.3f, 0.0f, 10.0f) == 0.0f);
}

TEST(mic_meter_colours_run_green_yellow_red) {
  CHECK(meter_colour(0.0f) == (Rgb{0x2E, 0xCC, 0x40}));
  CHECK(meter_colour(0.7f) == (Rgb{0xFF, 0xDC, 0x00}));
  CHECK(meter_colour(1.0f) == (Rgb{0xFF, 0x41, 0x36}));
  Rgb prev = meter_colour(0.0f);
  for (int i = 1; i <= 100; ++i) {  // redder all the way up, and less green once past yellow
    const float p = float(i) / 100.0f;
    const Rgb c = meter_colour(p);
    CHECK(c.r >= prev.r);
    if (p > 0.7f) CHECK(c.g <= prev.g);
    prev = c;
  }
}

TEST(mic_test_states_from_errors) {
  CHECK(mic_test_state(0) == MicTestState::Running);
  CHECK(mic_test_state(int32_t(0x80070005)) == MicTestState::Blocked);   // E_ACCESSDENIED: Windows privacy
  CHECK(mic_test_state(int32_t(0x80070490)) == MicTestState::NoDevice);  // E_NOTFOUND: no capture device
  CHECK(mic_test_state(int32_t(0x88890004)) == MicTestState::Failed);    // the device went away
  CHECK(mic_test_message(MicTestState::Blocked) == L"BLOCKED: WINDOWS PRIVACY");
  CHECK(mic_test_message(MicTestState::NoDevice) == L"NO MICROPHONE FOUND");
  CHECK(mic_test_message(MicTestState::Failed) == L"MICROPHONE FAILED");
  CHECK(mic_test_message(MicTestState::Running).empty());
  CHECK(mic_test_message(MicTestState::Off).empty());
}

TEST(listen_says_what_it_is_doing) {
  CHECK(listen_status(ListenState::Off, 0).empty());
  CHECK(listen_status(ListenState::Opening, 0) == L"OPENING");
  CHECK(listen_status(ListenState::Speak, kListenMs) == L"SPEAK: 5");
  CHECK(listen_status(ListenState::Speak, 4000) == L"SPEAK: 4");
  CHECK(listen_status(ListenState::Speak, 3999) == L"SPEAK: 4");
  CHECK(listen_status(ListenState::Speak, 0) == L"SPEAK: 1");
  CHECK(listen_status(ListenState::Working, 0) == L"WORKING");
  CHECK(listen_status(ListenState::Before, 0) == L"BEFORE");
  CHECK(listen_status(ListenState::After, 0) == L"AFTER");
  CHECK(listen_status(ListenState::NoFilter, 0) == L"NO FILTER");
  CHECK(!listen_busy(ListenState::Off) && !listen_busy(ListenState::NoFilter));
  const SettingsLayout l = settings_layout({24, 30, 60, 120}, kPickerLabelChars);
  for (ListenState s : {ListenState::Opening, ListenState::Speak, ListenState::Working, ListenState::Before, ListenState::After, ListenState::NoFilter})
    CHECK(small_text_w(listen_status(s, kListenMs).size()) <= l.listen_status.w());
  for (ListenState s : {ListenState::Opening, ListenState::Speak, ListenState::Working, ListenState::Before, ListenState::After}) CHECK(listen_busy(s));
}

TEST(settings_layout_mic_test_row) {
  const SettingsLayout l = settings_layout({24, 30, 60, 120}, kPickerLabelChars);
  CHECK(l.mic_test.t == l.mic.t && l.mic_test.b == l.mic.b);
  CHECK(l.mic_test.l >= l.mic.r + 8);
  CHECK(l.mic_meter.l >= l.mic_test.r + 8);
  CHECK(l.mic_meter.r <= l.cards[1].frame.r - 2 - 8);  // inside the AUDIO card's content
  CHECK(l.mic_meter.t >= l.mic.t && l.mic_meter.b <= l.mic.b);
  for (MicTestState s : {MicTestState::Blocked, MicTestState::NoDevice, MicTestState::Failed})
    CHECK(small_text_w(mic_test_message(s).size()) <= l.mic_meter.w());
}
