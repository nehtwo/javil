#include "ui/sound_player.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace javil {

namespace {
constexpr int kRate = 48000;
constexpr size_t kSlots = 8;
constexpr size_t kWavHeader = 44;  // make_wav's

std::vector<uint8_t> wav_for(Sound sound, int volume) {
  return make_wav(synth_sound(sound, kRate, float(volume) / 100.0f), kRate);
}

// SND_ASYNC reads the memory until the sound ends, and a purge only asks it to stop. So the buffers are never freed
// (they are leaked on purpose, so nothing is destroyed at exit under a playing sound) and a slot is reused only after
// kSlots newer plays, each of which purged the one before it.
struct Slot {
  std::vector<uint8_t> wav;
  bool wipe = false;  // from play_wav_async: stop_wav() silences it
};
Slot* g_slots = nullptr;
size_t g_next = 0;
bool g_started = false;  // winmm is touched only once a sound has been started: an OFF slider loads nothing

void purge() {
  if (g_started) PlaySoundW(nullptr, nullptr, SND_PURGE);
}

void start(std::vector<uint8_t> wav, bool wipe) {
  if (!g_slots) g_slots = new Slot[kSlots];
  g_started = true;
  Slot& s = g_slots[g_next];
  g_next = (g_next + 1) % kSlots;
  s.wav = std::move(wav);
  s.wipe = wipe;
  PlaySoundW(reinterpret_cast<LPCWSTR>(s.wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}
}  // namespace

void play_sound_sync(Sound sound, int volume) {
  if (volume <= 0) return;
  const std::vector<uint8_t> wav = wav_for(sound, volume);
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
}

void play_sound_async(Sound sound, int volume) {
  purge();
  if (volume > 0) start(wav_for(sound, volume), false);
}

void play_wav_async(std::vector<uint8_t> wav) {
  purge();
  if (wav.size() > kWavHeader) start(std::move(wav), true);
}

void stop_wav() {
  if (!g_slots) return;
  purge();
  for (size_t i = 0; i < kSlots; ++i) {
    Slot& s = g_slots[i];
    if (s.wipe) std::fill(s.wav.begin() + kWavHeader, s.wav.end(), uint8_t(0));
    s.wipe = false;
  }
}

}  // namespace javil
