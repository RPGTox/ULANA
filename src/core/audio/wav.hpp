// WAV files: designed voices and saved mic input are written as 16-bit PCM mono;
// reading accepts PCM 16/24/32-bit and float 32-bit, mono or multi-channel (mixed down to mono).
// Bytes only: file access goes through IFileSystem (read_bytes / write_atomic).
#pragma once

#include <string>
#include <string_view>

#include "core/audio/audio_buffer.hpp"
#include "core/expected.hpp"

namespace ulana {

// 16-bit PCM mono WAV of `audio` (samples clamped to -1..1).
std::string encode_wav_pcm16(const AudioBuffer& audio);
// Parses a WAV file; error text names the problem.
Expected<AudioBuffer, std::string> decode_wav(std::string_view bytes);

}  // namespace ulana
