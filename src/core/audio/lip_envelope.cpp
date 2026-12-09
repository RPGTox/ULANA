#include "core/audio/lip_envelope.hpp"

#include <algorithm>
#include <cmath>

namespace ulana {

std::vector<float> lip_envelope(const AudioBuffer& audio, double rate_hz) {
  std::vector<float> out;
  if (audio.empty() || audio.sample_rate <= 0 || rate_hz <= 0) return out;
  const std::size_t window = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(audio.sample_rate / rate_hz)));
  std::vector<double> rms;
  for (std::size_t start = 0; start < audio.samples.size(); start += window) {
    const std::size_t end = std::min(audio.samples.size(), start + window);
    double sum = 0;
    for (std::size_t i = start; i < end; ++i) sum += double(audio.samples[i]) * audio.samples[i];
    rms.push_back(std::sqrt(sum / double(end - start)));
  }
  const double peak = *std::max_element(rms.begin(), rms.end());
  out.reserve(rms.size());
  for (double r : rms) {
    const double v = peak > 1e-6 ? std::clamp(r / peak, 0.0, 1.0) : 0.0;
    out.push_back(static_cast<float>(std::round(v * 100.0) / 100.0));
  }
  return out;
}

}  // namespace ulana
