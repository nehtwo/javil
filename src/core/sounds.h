#pragma once
// The action sounds, synthesised in code: no audio files. Pure; the processes play the WAV with PlaySoundW.
#include <cstdint>
#include <vector>

namespace javil {

// What each sound announces. GifStart and GifStop share one volume setting.
enum class Sound { RecordStart, RecordStop, ReplaySaved, Screenshot, GifStart, GifStop, Moment };

// One sound as interleaved stereo 16-bit PCM at `sample_rate`, in the style of a 90s PC: square and pulse waves,
// 8-bit steps, short and clean (ramps of a few ms, so only the clicks that are meant to click). The peak is half of
// full scale (-6 dBFS) at volume 1 at most: the sounds are levelled by RMS (about -15 dBFS), so a ding and a click
// are about as loud; `volume` (0..1, clamped) scales it linearly and 0 gives silence. Deterministic.
//  RecordStart  C6 then G6 squares, a bright rising ding (220 ms).
//  RecordStop   G5 then C5, the same ding lower and falling (220 ms).
//  ReplaySaved  the G major scale, G5 up to G6, in pulse notes, the top G held (900 ms).
//  Screenshot   a camera shutter: two crunchy noise clicks 75 ms apart, a low thump under the first (100 ms).
//  GifStart     a click, then a rising film-wind whirr (300 ms).
//  GifStop      a falling whirr, then a click (275 ms).
//  Moment       a short high tick, for a moment marked in the instant replay (55 ms).
std::vector<int16_t> synth_sound(Sound s, int sample_rate, float volume);

// A complete in-memory .wav file (44-byte RIFF header, PCM, 2 channels, 16-bit) holding `stereo`.
std::vector<uint8_t> make_wav(const std::vector<int16_t>& stereo, int sample_rate);

}  // namespace javil
