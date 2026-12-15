#include "ui/sound_player.h"

#include <windows.h>
#include <mmsystem.h>

#include <vector>

namespace javil {

namespace {
constexpr int kRate = 48000;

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
  static std::vector<uint8_t> wav;  // must outlive the playback: replaced only after it was stopped
  PlaySoundW(nullptr, nullptr, SND_PURGE);
  if (volume <= 0) return;
  wav = wav_for(sound, volume);
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

}  // namespace javil
