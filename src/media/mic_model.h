#pragma once
// NOISE SUPPRESSION's filter, with the models embedded in javil.exe. Only the recorder, the replay and Settings' LISTEN
// call it: until then the models are never read from the file.
#include "core/mic_denoise.h"

namespace javil {

// A filter for one sound: DPDFNet, or RNNoise where that can't run; empty when neither can be made. Takes about 0.2 s.
// Call it, and let the filter go, on a thread where COM is initialised as multithreaded.
Denoiser load_mic_denoiser();

}  // namespace javil
