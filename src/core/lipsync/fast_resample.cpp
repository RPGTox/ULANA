#include "core/lipsync/fast_resample.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "core/audio/resample.hpp"

namespace ulana::lipsync {

namespace {
int16_t to16(double v) { return static_cast<int16_t>(std::lround(std::clamp(v, -1.0, 1.0) * 32767.0)); }
}  // namespace

std::vector<int16_t> to_pcm16_at(const AudioBuffer& in, int target_rate) {
  std::vector<int16_t> out;
  if (in.samples.empty() || target_rate <= 0 || in.sample_rate <= 0) return out;
  if (in.sample_rate == target_rate) {
    out.reserve(in.samples.size());
    for (float s : in.samples) out.push_back(to16(s));
    return out;
  }
  // Output sample i sits at input position i * M / L (L / M = target / input, reduced).
  const int g = std::gcd(in.sample_rate, target_rate);
  const long long L = target_rate / g, M = in.sample_rate / g;
  if (L > 640) {  // unusual rate pair: the general converter
    const auto r = resample(in, target_rate);
    out.reserve(r.samples.size());
    for (float s : r.samples) out.push_back(to16(s));
    return out;
  }
  constexpr int kHalfTaps = 16;
  constexpr double kPi = 3.14159265358979323846;
  const double ratio = static_cast<double>(target_rate) / in.sample_rate;
  const double cutoff = std::min(1.0, ratio);
  const double window_half = kHalfTaps / cutoff;
  const int span = static_cast<int>(std::ceil(window_half));
  const int taps = 2 * span + 1;
  // Phase p = (i * M) mod L: the output sample is p / L of an input sample after input index (i * M) / L.
  std::vector<double> kernel(static_cast<std::size_t>(L * taps));
  for (long long p = 0; p < L; ++p) {
    const double frac = static_cast<double>(p) / static_cast<double>(L);
    double norm = 0;
    for (int k = 0; k < taps; ++k) {
      const double d = static_cast<double>(k - span) - frac;  // input offset from the center
      double v = 0;
      if (std::abs(d) <= window_half) {
        const double x = d * cutoff;
        const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x);
        const double t = d / window_half;
        v = sinc * (0.42 + 0.5 * std::cos(kPi * t) + 0.08 * std::cos(2 * kPi * t));
      }
      kernel[static_cast<std::size_t>(p * taps + k)] = v;
      norm += v;
    }
    if (norm != 0)
      for (int k = 0; k < taps; ++k) kernel[static_cast<std::size_t>(p * taps + k)] /= norm;
  }
  const auto n_in = static_cast<long long>(in.samples.size());
  const auto n_out = static_cast<std::size_t>(std::llround(static_cast<double>(n_in) * ratio));
  out.resize(n_out);
  for (std::size_t i = 0; i < n_out; ++i) {
    const long long pos = static_cast<long long>(i) * M;
    const long long base = pos / L;
    const long long phase = pos % L;
    const double* kr = &kernel[static_cast<std::size_t>(phase * taps)];
    double acc = 0;
    const long long first = base - span;
    if (first >= 0 && first + taps <= n_in) {
      const float* x = &in.samples[static_cast<std::size_t>(first)];
      for (int k = 0; k < taps; ++k) acc += kr[k] * x[k];
    } else {  // edges: renormalize over the samples that exist
      double norm = 0;
      for (int k = 0; k < taps; ++k) {
        const long long j = first + k;
        if (j < 0 || j >= n_in) continue;
        acc += kr[k] * in.samples[static_cast<std::size_t>(j)];
        norm += kr[k];
      }
      if (norm != 0) acc /= norm;
    }
    out[i] = to16(acc);
  }
  return out;
}

}  // namespace ulana::lipsync
