// PanningSpatializer (panning only in v1): left / right gains of a voice
// from its listener-relative position.
//   pan = strength * x / (|x| + |z|); equal-power law L = cos(theta), R = sin(theta), theta = (pan+1)*pi/4
//   distance gain: min_dist / (min_dist + rolloff * (d - min_dist)) beyond min_dist, held at its
//   max_dist value farther, never below min_volume; behind the listener (z < 0) x rear_gain.
//   no position or (0,0,0): centered, full volume. Centered voices get 1/sqrt(2) per side * sqrt(2)
//   = 1, so a centered spatial voice is as loud as a non-spatial one.
#pragma once

#include "core/audio/spatializer.hpp"

namespace ulana {

class PanningSpatializer final : public ISpatializer {
 public:
  StereoGains gains(const std::optional<SpeakerPosition>& position, const SpatialSettings& s) const override;
};

}  // namespace ulana
