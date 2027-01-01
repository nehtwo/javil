#include "core/capture_state.h"

#include <algorithm>

#include "core/replay_logic.h"

namespace javil {
namespace {
constexpr uint32_t kBusy = 1, kRecording = 2, kReplayOn = 4, kRunning = 8, kBlocked = 16, kSaving = 32, kKnown = 1u << 31;
constexpr int kSecondsShift = 8, kMostSeconds = (1 << 23) - 1;
}  // namespace

LRESULT pack_state(const CaptureState& s) {
  uint32_t v = s.known ? kKnown : 0;
  for (const auto& [on, bit] : {std::pair{s.busy, kBusy}, {s.recording, kRecording}, {s.replay_on, kReplayOn},
                                {s.replay_running, kRunning}, {s.replay_blocked, kBlocked}, {s.saving, kSaving}})
    if (on) v |= bit;
  return LRESULT(v | uint32_t(std::clamp(s.seconds, 0, kMostSeconds)) << kSecondsShift);
}

CaptureState unpack_state(LRESULT reply) {
  const uint32_t v = uint32_t(reply);
  if (!(v & kKnown)) return {};
  return {true,           (v & kBusy) != 0,    (v & kRecording) != 0, (v & kReplayOn) != 0, (v & kRunning) != 0,
          (v & kBlocked) != 0, (v & kSaving) != 0, int(v >> kSecondsShift) & kMostSeconds};
}

std::vector<std::wstring> capture_line(const CaptureState& s, ReplayMode mode, int minutes, std::optional<uint64_t> free_bytes) {
  std::vector<std::wstring> v;
  if (!s.known) v = {L"JAVIL IS NOT RUNNING"};
  else if (!s.replay_on) v = {L"REPLAY OFF"};
  else if (s.replay_running) v = {L"REPLAY ON", L"LAST " + std::to_wstring(minutes) + L" MIN"};
  else if (s.replay_blocked) v = {L"REPLAY STOPPED"};
  else if (s.busy) v = {L"REPLAY PAUSED"};
  else v = {replay_films_screen(mode) ? L"REPLAY STARTS" : L"REPLAY WAITS FOR A GAME"};
  if (free_bytes) {  // as Explorer counts it
    const uint64_t mb = *free_bytes >> 20;
    v.push_back((mb >= 1024 ? std::to_wstring(mb >> 10) + L" GB" : std::to_wstring(mb) + L" MB") + L" FREE");
  }
  return v;
}

RecordButton record_button(const CaptureState& s) {
  return !s.known ? RecordButton::Off : s.recording ? RecordButton::Stop : s.busy ? RecordButton::Off : RecordButton::Record;
}

bool can_save_replay(const CaptureState& s) { return s.known && s.replay_running && !s.saving; }

}  // namespace javil
