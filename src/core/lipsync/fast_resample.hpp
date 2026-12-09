// Fast rational resampling for the aligner: the clip is converted to the aligner
// model's rate (16 kHz) on every line, so the per-tap sin / cos of core/audio/resample (made for one conversion
// per line at playback) cost more than the alignment itself. Polyphase windowed-sinc with the kernel computed once
// per phase; same cutoff and window as core/audio/resample. Only the aligner's copy is converted.
#pragma once

#include <cstdint>
#include <vector>

#include "core/audio/audio_buffer.hpp"

namespace ulana::lipsync {

// Mono float at any rate -> 16-bit PCM at `target_rate`.
std::vector<int16_t> to_pcm16_at(const AudioBuffer& in, int target_rate);

}  // namespace ulana::lipsync
