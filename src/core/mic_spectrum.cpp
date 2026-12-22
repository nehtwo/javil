#include "core/mic_spectrum.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace javil {

MicSpectrum::MicSpectrum() {
  constexpr double kPi = std::numbers::pi;
  for (int i = 0; i < kWindow; ++i) {
    const double s = std::sin(0.5 * kPi * (i + 0.5) / kSpectrumHop);
    window_[size_t(i)] = float(std::sin(0.5 * kPi * s * s));
    const double a = -2.0 * kPi * i / kWindow;
    turn_[size_t(i)] = {float(std::cos(a)), float(std::sin(a))};
  }
}

// Splits by the factors of 960: 2, 3 and 5.
void MicSpectrum::fft(const Complex* in, Complex* out, int n, int step) const {
  if (n == 1) {
    *out = *in;
    return;
  }
  const int parts = n % 2 == 0 ? 2 : n % 3 == 0 ? 3 : 5, m = n / parts;
  for (int i = 0; i < parts; ++i) fft(in + i * step, out + i * m, m, step * parts);
  std::array<Complex, 5> t{};
  for (int k = 0; k < m; ++k) {
    for (int i = 0; i < parts; ++i) t[size_t(i)] = out[i * m + k] * turn_[size_t(i * k * (kWindow / n) % kWindow)];
    for (int j = 0; j < parts; ++j) {
      Complex s = t[0];
      for (int i = 1; i < parts; ++i) s += t[size_t(i)] * turn_[size_t(i * j * (kWindow / parts) % kWindow)];
      out[j * m + k] = s;
    }
  }
}

void MicSpectrum::analyse(const float* in, float* bins) {
  std::copy(heard_.begin() + kSpectrumHop, heard_.end(), heard_.begin());
  std::copy(in, in + kSpectrumHop, heard_.begin() + kSpectrumHop);
  for (size_t i = 0; i < size_t(kWindow); ++i) time_[i] = heard_[i] * window_[i];
  fft(time_.data(), freq_.data(), kWindow, 1);
  for (size_t i = 0; i < size_t(kSpectrumBins); ++i) {
    bins[2 * i] = freq_[i].real();
    bins[2 * i + 1] = freq_[i].imag();
  }
}

void MicSpectrum::synthesise(const float* bins, float* out) {
  // The way back is the way there with the imaginary parts turned round; the upper half mirrors the lower.
  for (size_t i = 0; i < size_t(kSpectrumBins); ++i) time_[i] = {bins[2 * i], -bins[2 * i + 1]};
  for (size_t i = 1; i + 1 < size_t(kSpectrumBins); ++i) time_[size_t(kWindow) - i] = std::conj(time_[i]);
  fft(time_.data(), freq_.data(), kWindow, 1);
  for (size_t i = 0; i < size_t(kWindow); ++i) sum_[i] += freq_[i].real() / float(kWindow) * window_[i];
  std::copy(sum_.begin(), sum_.begin() + kSpectrumHop, out);
  std::copy(sum_.begin() + kSpectrumHop, sum_.end(), sum_.begin());
  std::fill(sum_.begin() + kSpectrumHop, sum_.end(), 0.0f);
}

}  // namespace javil
