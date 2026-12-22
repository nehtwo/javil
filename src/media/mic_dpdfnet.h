#pragma once
// DPDFNet, NOISE SUPPRESSION's main filter, run by the machine learning engine that is part of Windows.
#include "core/mic_denoise.h"

namespace javil {

// The filter with the model in `model` (res/dpdfnet.onnx), which is only read during the call (about 0.2 s). Empty when
// this Windows can't run the model, or this processor not comfortably fast enough. A copy shares the filter's state. Call
// it, and let the last copy go, on a thread where COM is initialised as multithreaded.
Denoiser make_dpdfnet(const void* model, size_t bytes);

}  // namespace javil
