#include "core/mic_meter.h"

#include <algorithm>
#include <cmath>

namespace javil {
namespace {

constexpr float kFloorDb = -60.0f;
constexpr float kFallPerSecond = 1.5f;
constexpr float kYellowAt = 0.7f;
constexpr Rgb kGreen{0x2E, 0xCC, 0x40}, kYellow{0xFF, 0xDC, 0x00}, kRed{0xFF, 0x41, 0x36};

uint8_t mix(uint8_t a, uint8_t b, float t) { return uint8_t(std::lround(float(a) + (float(b) - float(a)) * t)); }
Rgb mix(Rgb a, Rgb b, float t) { return {mix(a.r, b.r, t), mix(a.g, b.g, t), mix(a.b, b.b, t)}; }

}  // namespace

float peak_of(const float* samples, size_t count) {
  float peak = 0.0f;
  for (size_t i = 0; i < count; ++i) peak = std::max(peak, std::abs(samples[i]));
  return peak;
}

float meter_position(float peak) {
  if (!(peak > 0.0f)) return 0.0f;
  const float db = 20.0f * std::log10(peak);
  return std::clamp((db - kFloorDb) / -kFloorDb, 0.0f, 1.0f);
}

float meter_fall(float shown, float target, float dt_s) {
  if (target >= shown) return target;
  return std::max(target, shown - kFallPerSecond * dt_s);
}

Rgb meter_colour(float position) {
  const float p = std::clamp(position, 0.0f, 1.0f);
  if (p <= kYellowAt) return mix(kGreen, kYellow, p / kYellowAt);
  return mix(kYellow, kRed, (p - kYellowAt) / (1.0f - kYellowAt));
}

MicTestState mic_test_state(int32_t hr) {
  if (hr >= 0) return MicTestState::Running;
  if (hr == int32_t(0x80070005)) return MicTestState::Blocked;   // E_ACCESSDENIED: Windows privacy settings
  if (hr == int32_t(0x80070490)) return MicTestState::NoDevice;  // E_NOTFOUND: no capture device at all
  return MicTestState::Failed;
}

std::wstring_view mic_test_message(MicTestState s) {
  switch (s) {
    case MicTestState::NoDevice: return L"NO MICROPHONE FOUND";
    case MicTestState::Blocked: return L"BLOCKED: WINDOWS PRIVACY";
    case MicTestState::Failed: return L"MICROPHONE FAILED";
    default: return L"";
  }
}

bool listen_busy(ListenState s) { return s != ListenState::Off && s != ListenState::NoFilter; }

std::wstring listen_status(ListenState s, int ms_left) {
  switch (s) {
    case ListenState::Opening: return L"OPENING";
    case ListenState::Speak: return L"SPEAK: " + std::to_wstring(std::clamp((ms_left + 999) / 1000, 1, kListenMs / 1000));
    case ListenState::Working: return L"WORKING";
    case ListenState::Before: return L"BEFORE";
    case ListenState::After: return L"AFTER";
    case ListenState::NoFilter: return L"NO FILTER";
    default: return L"";
  }
}

MicLine mic_line(MicTestState test, ListenState listen, int ms_left) {
  if (const std::wstring_view error = mic_test_message(test); !error.empty()) return {std::wstring(error), false};
  const std::wstring said = listen_status(listen, ms_left);
  return {said.empty() ? L"MIC LEVEL" : said, true};
}

}  // namespace javil
