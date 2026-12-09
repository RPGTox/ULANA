// AudioBuffer: mono float samples in -1..1 at a sample rate. TTS output
// is 24 kHz, microphone input 16 kHz.
#pragma once

#include <cstddef>
#include <vector>

namespace ulana {

inline constexpr int kTtsSampleRate = 24000;
inline constexpr int kMicSampleRate = 16000;

struct AudioBuffer {
  std::vector<float> samples;
  int sample_rate = kTtsSampleRate;

  bool empty() const { return samples.empty(); }
  double duration_s() const { return sample_rate > 0 ? static_cast<double>(samples.size()) / sample_rate : 0.0; }
};

}  // namespace ulana
