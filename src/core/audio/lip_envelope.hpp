// Lip envelope: a generic mouth-open curve for any game: the clip's loudness (RMS) at a
// fixed rate, scaled to 0..1 by the clip's loudest window. No game-specific lip format here.
#pragma once

#include <vector>

#include "core/audio/audio_buffer.hpp"

namespace ulana {

inline constexpr double kLipEnvelopeRateHz = 30.0;

// One value per 1/rate_hz seconds of the clip (the last window may be shorter), each in 0..1, two decimals.
std::vector<float> lip_envelope(const AudioBuffer& audio, double rate_hz = kLipEnvelopeRateHz);

}  // namespace ulana
