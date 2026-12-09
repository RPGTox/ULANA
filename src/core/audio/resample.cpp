#include "core/audio/resample.hpp"

#include <algorithm>
#include <cmath>

namespace ulana {

AudioBuffer resample(const AudioBuffer& in, int target_rate) {
  if (in.sample_rate == target_rate || target_rate <= 0 || in.sample_rate <= 0) return in;
  if (in.samples.empty()) return AudioBuffer{{}, target_rate};
  constexpr int kHalfTaps = 16;
  constexpr double kPi = 3.14159265358979323846;
  const double ratio = static_cast<double>(target_rate) / in.sample_rate;
  const double cutoff = std::min(1.0, ratio);  // relative to the input Nyquist
  const double window_half = kHalfTaps / cutoff;  // input samples covered on each side
  const std::size_t n_out = static_cast<std::size_t>(std::llround(static_cast<double>(in.samples.size()) * ratio));
  AudioBuffer out;
  out.sample_rate = target_rate;
  out.samples.resize(n_out);
  const auto n_in = static_cast<long long>(in.samples.size());
  for (std::size_t i = 0; i < n_out; ++i) {
    const double center = static_cast<double>(i) / ratio;
    const long long first = static_cast<long long>(std::ceil(center - window_half));
    const long long last = static_cast<long long>(std::floor(center + window_half));
    double acc = 0, norm = 0;
    for (long long j = std::max<long long>(first, 0); j <= std::min(last, n_in - 1); ++j) {
      const double x = (static_cast<double>(j) - center) * cutoff;
      const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x);
      const double t = (static_cast<double>(j) - center) / window_half;  // -1..1
      const double w = 0.42 + 0.5 * std::cos(kPi * t) + 0.08 * std::cos(2 * kPi * t);  // Blackman
      const double k = sinc * w;
      acc += in.samples[static_cast<std::size_t>(j)] * k;
      norm += k;
    }
    out.samples[i] = norm != 0 ? static_cast<float>(acc / norm) : 0.0f;
  }
  return out;
}

}  // namespace ulana
