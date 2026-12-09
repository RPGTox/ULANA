// Spatial audio types and ISpatializer (panning only in v1, HRTF later behind the same interface).
#pragma once

#include <optional>

namespace ulana {

// SpeakerPosition: listener space, meters, +X right, +Y up, +Z forward.
struct SpeakerPosition {
  float x = 0, y = 0, z = 0;
  bool operator==(const SpeakerPosition&) const = default;
};

// Spatial settings (from [Audio]).
struct SpatialSettings {
  bool enabled = true;
  float min_distance = 1.0f;
  float max_distance = 30.0f;
  float rolloff = 1.0f;
  float min_volume = 0.25f;
  float strength = 1.0f;
  float rear_gain = 0.85f;
  float smoothing_ms = 50.0f;
};

struct StereoGains {
  float left = 1.0f, right = 1.0f;
};

class ISpatializer {
 public:
  virtual ~ISpatializer() = default;
  virtual StereoGains gains(const std::optional<SpeakerPosition>& position, const SpatialSettings& settings) const = 0;
};

}  // namespace ulana
