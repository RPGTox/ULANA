// Post-processing of a synthesised line:
// silence trim with lead-in / tail, loudness normalised on the speech frames, soft limiter, short
// fades. Pure function on float samples; every value comes from the [TTS] settings.
#pragma once

#include "core/audio/audio_buffer.hpp"

namespace ulana {

struct PostProcessSettings {
  double trim_threshold_db = -45;  // a 10 ms frame is speech when its peak is above this
  double lead_in_s = 0.10;         // kept (or padded with silence) before the first speech frame
  double tail_s = 0.02;            // kept after the last speech frame
  double target_rms_db = -18;      // loudness of the speech frames after normalisation
  double max_gain_db = 24;         // never amplify more than this (noise)
  double limiter_knee_db = -1;     // soft limiter above this level
  double fade_ms = 5;              // fade-in / fade-out at the cut points
};

struct PostProcessResult {
  AudioBuffer audio;      // empty when the line had no speech at all
  double gain_db = 0;     // gain applied by the normalisation
  double speech_rms_db = -100;
};

PostProcessResult post_process(const AudioBuffer& in, const PostProcessSettings& s);

// RMS level in dBFS of samples [from, to) (-100 for silence).
double rms_db(const AudioBuffer& a, std::size_t from = 0, std::size_t to = static_cast<std::size_t>(-1));

}  // namespace ulana
