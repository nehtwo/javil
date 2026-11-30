#pragma once
// The save chime, synthesised in code: no audio files. Pure; the recorder plays the WAV with PlaySoundW.
#include <cstdint>
#include <vector>

namespace javil {

// The guide's success chime, 1.2 s of interleaved stereo 16-bit PCM at `sample_rate`: detuned sawtooth pairs (+-7
// cents) on E3 B3 D#4 F#4 G#4 through a one-pole low-pass that opens from 500 Hz to 2.8 kHz in 150 ms and settles at
// 900 Hz, with a 140 ms echo (0.32 feedback). The peak is `volume` (0..1) of full scale. Deterministic.
std::vector<int16_t> synth_chime(int sample_rate, float volume);

// A complete in-memory .wav file (44-byte RIFF header, PCM, 2 channels, 16-bit) holding `stereo`.
std::vector<uint8_t> make_wav(const std::vector<int16_t>& stereo, int sample_rate);

}  // namespace javil
