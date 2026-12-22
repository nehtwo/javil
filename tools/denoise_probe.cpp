// Runs NOISE SUPPRESSION over a file, for comparing by ear and timing it; not shipped.
//   javil_denoise_probe <in.wav> <out.wav> [rnnoise]     48 kHz 16-bit PCM, mono or stereo
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/audio_mix.h"
#include "core/mic_denoise.h"
#include "core/sounds.h"
#include "media/mic_dpdfnet.h"

namespace {

std::vector<uint8_t> read_file(const char* path) {
  std::vector<uint8_t> b;
  FILE* f = nullptr;
  if (fopen_s(&f, path, "rb") != 0 || !f) return b;
  uint8_t chunk[65536];
  for (size_t n; (n = fread(chunk, 1, sizeof chunk, f)) > 0;) b.insert(b.end(), chunk, chunk + n);
  fclose(f);
  return b;
}

template <class T>
T at(const std::vector<uint8_t>& b, size_t i) {
  T v{};
  if (i + sizeof v <= b.size()) std::memcpy(&v, b.data() + i, sizeof v);
  return v;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3 && argc != 4) return std::puts("usage: javil_denoise_probe <in.wav> <out.wav> [rnnoise]"), 2;
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
  const std::vector<uint8_t> in = read_file(argv[1]);
  const std::vector<uint8_t> model = read_file(argc == 4 ? JAVIL_RNNOISE_BIN : JAVIL_DPDFNET_ONNX);
  std::vector<float> stereo;
  int channels = 0;
  for (size_t i = 12; i + 8 <= in.size();) {
    const uint32_t size = at<uint32_t>(in, i + 4);
    if (!std::memcmp(&in[i], "fmt ", 4)) {
      if (at<uint32_t>(in, i + 12) == uint32_t(javil::kMixRate) && at<uint16_t>(in, i + 22) == 16) channels = at<uint16_t>(in, i + 10);
    } else if (!std::memcmp(&in[i], "data", 4) && (channels == 1 || channels == 2)) {
      const size_t step = size_t(channels) * 2;
      for (size_t k = i + 8; k + step <= std::min(in.size(), i + 8 + size_t(size)); k += step) {
        stereo.push_back(float(at<int16_t>(in, k)) / 32768.0f);
        stereo.push_back(float(at<int16_t>(in, k + step - 2)) / 32768.0f);
      }
      break;
    }
    i += 8 + size_t(size) + (size & 1);
  }
  if (stereo.empty()) return std::puts("not a 48 kHz 16-bit mono or stereo .wav"), 3;
  const javil::Denoiser fn = argc == 4 ? javil::make_rnnoise(model.data(), model.size()) : javil::make_dpdfnet(model.data(), model.size());
  if (!fn) return std::puts("no filter"), 4;
  const auto t0 = std::chrono::steady_clock::now();
  const std::vector<float> clean = javil::denoise_all(fn, stereo);
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::vector<int16_t> pcm;
  for (float v : clean) pcm.push_back(javil::pcm16(v));
  const std::vector<uint8_t> wav = javil::make_wav(pcm, javil::kMixRate);
  FILE* f = nullptr;
  if (fopen_s(&f, argv[2], "wb") != 0 || !f) return std::puts("can't write the output"), 5;
  fwrite(wav.data(), 1, wav.size(), f);
  fclose(f);
  const double length = double(stereo.size() / 2) / javil::kMixRate;
  std::printf("%.1f s of sound in %.0f ms: %.2f %% of one core\n", length, took * 1000.0, took / length * 100.0);
  return 0;
}
