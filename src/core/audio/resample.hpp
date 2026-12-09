// Sample-rate conversion in the core: TTS lines (24 kHz) are converted once, on the
// TTS worker, to the output device's rate before playback. Windowed-sinc (Blackman, 32 taps), with
// the cutoff at the lower of the two Nyquist frequencies. OS-free, no dependency, unit-tested.
#pragma once

#include "core/audio/audio_buffer.hpp"

namespace ulana {

AudioBuffer resample(const AudioBuffer& in, int target_rate);

}  // namespace ulana
