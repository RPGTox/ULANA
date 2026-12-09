#include "core/audio/panning_spatializer.hpp"

#include <algorithm>
#include <cmath>

namespace ulana {

StereoGains PanningSpatializer::gains(const std::optional<SpeakerPosition>& pos, const SpatialSettings& s) const {
  if (!s.enabled || !pos || (pos->x == 0 && pos->y == 0 && pos->z == 0)) return {1.0f, 1.0f};
  constexpr float kPi = 3.14159265358979f;
  const float horiz = std::abs(pos->x) + std::abs(pos->z);
  const float pan = horiz > 1e-6f ? std::clamp(s.strength, 0.0f, 1.0f) * pos->x / horiz : 0.0f;
  const float theta = (pan + 1.0f) * kPi / 4.0f;
  // Equal power, scaled so that the center (cos = sin = 0.707) is unity on both sides.
  float left = std::cos(theta) * std::sqrt(2.0f);
  float right = std::sin(theta) * std::sqrt(2.0f);

  const float d = std::sqrt(pos->x * pos->x + pos->y * pos->y + pos->z * pos->z);
  const float min_d = std::max(0.01f, s.min_distance);
  const float max_d = std::max(min_d, s.max_distance);
  float g = 1.0f;
  if (d > min_d) {
    const float dd = std::min(d, max_d);
    g = min_d / (min_d + s.rolloff * (dd - min_d));
  }
  g = std::clamp(g, std::clamp(s.min_volume, 0.0f, 1.0f), 1.0f);
  if (pos->z < 0) g *= std::clamp(s.rear_gain, 0.0f, 1.0f);
  left *= g;
  right *= g;
  return {left, right};
}

}  // namespace ulana
