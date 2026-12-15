#include "ui/sound_player.h"

#include <windows.h>
#include <mmsystem.h>

#include <vector>

namespace javil {

namespace {
constexpr int kRate = 48000;
constexpr size_t kSlots = 8;

std::vector<uint8_t> wav_for(Sound sound, int volume) {
  return make_wav(synth_sound(sound, kRate, float(volume) / 100.0f), kRate);
}
}  // namespace

void play_sound_sync(Sound sound, int volume) {
  if (volume <= 0) return;
  const std::vector<uint8_t> wav = wav_for(sound, volume);
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
}

void play_sound_async(Sound sound, int volume) {
  // SND_ASYNC reads the memory until the sound ends, and a purge only asks it to stop. So the buffers are never
  // freed (they are leaked on purpose, so nothing is destroyed at exit under a playing sound) and a slot is reused
  // only after kSlots newer plays, each of which purged the one before it.
  static std::vector<uint8_t>* const slots = new std::vector<uint8_t>[kSlots];
  static size_t next = 0;
  static bool started = false;  // winmm is touched only once a sound has been started: an OFF slider loads nothing
  if (started) PlaySoundW(nullptr, nullptr, SND_PURGE);
  if (volume <= 0) return;
  started = true;
  std::vector<uint8_t>& wav = slots[next];
  next = (next + 1) % kSlots;
  wav = wav_for(sound, volume);
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

}  // namespace javil
