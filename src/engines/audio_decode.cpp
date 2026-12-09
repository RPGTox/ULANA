#include "engines/audio_decode.hpp"

#include <miniaudio.h>

#include <vector>

namespace ulana::engines {

Expected<AudioBuffer, std::string> decode_audio(std::string_view bytes, int target_rate) {
  if (bytes.empty()) return unexpected(std::string("empty file"));
  ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 1, static_cast<ma_uint32>(target_rate));
  ma_decoder dec;
  if (ma_decoder_init_memory(bytes.data(), bytes.size(), &cfg, &dec) != MA_SUCCESS)
    return unexpected(std::string("not a WAV, FLAC or MP3 file"));
  AudioBuffer out;
  out.sample_rate = target_rate;
  std::vector<float> chunk(4096);
  for (;;) {
    ma_uint64 got = 0;
    const ma_result r = ma_decoder_read_pcm_frames(&dec, chunk.data(), chunk.size(), &got);
    out.samples.insert(out.samples.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
    if (r != MA_SUCCESS || got < chunk.size()) break;
  }
  ma_decoder_uninit(&dec);
  if (out.samples.empty()) return unexpected(std::string("no audio in the file"));
  return out;
}

}  // namespace ulana::engines
