// Audio file decoding for the engines: WAV, FLAC and MP3 from bytes (read through
// IFileSystem by the caller), to mono float at a requested rate, with miniaudio's decoders.
#pragma once

#include <string>
#include <string_view>

#include "core/audio/audio_buffer.hpp"
#include "core/expected.hpp"

namespace ulana::engines {

Expected<AudioBuffer, std::string> decode_audio(std::string_view bytes, int target_rate);

}  // namespace ulana::engines
