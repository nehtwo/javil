#pragma once
// The spectrum NOISE SUPPRESSION's model works on: 960 samples under a Vorbis window, 480 further every time.
#include <array>
#include <complex>

namespace javil {

constexpr int kSpectrumHop = 480;
constexpr int kSpectrumBins = 481;  // 0 to 24 kHz

// One sound's way into the spectrum and back. An unchanged spectrum gives the sound back kSpectrumHop samples late.
class MicSpectrum {
 public:
  MicSpectrum();
  // The next kSpectrumHop samples in; `bins` gets kSpectrumBins pairs of real and imaginary part.
  void analyse(const float* in, float* bins);
  // `bins` as analyse() gives them; the next kSpectrumHop samples out.
  void synthesise(const float* bins, float* out);

 private:
  static constexpr int kWindow = 2 * kSpectrumHop;
  using Complex = std::complex<float>;
  void fft(const Complex* in, Complex* out, int n, int step) const;

  std::array<float, kWindow> window_{}, heard_{}, sum_{};
  std::array<Complex, kWindow> turn_{};  // e^(-2 pi i k / kWindow)
  std::array<Complex, kWindow> time_{}, freq_{};
};

}  // namespace javil
