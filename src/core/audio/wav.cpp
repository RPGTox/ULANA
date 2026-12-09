#include "core/audio/wav.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ulana {

namespace {
void put_u32(std::string& out, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xFF);
}
void put_u16(std::string& out, std::uint16_t v) {
  out += static_cast<char>(v & 0xFF);
  out += static_cast<char>(v >> 8);
}
std::uint32_t get_u32(std::string_view b, std::size_t at) {
  return std::uint32_t(std::uint8_t(b[at])) | (std::uint32_t(std::uint8_t(b[at + 1])) << 8) |
         (std::uint32_t(std::uint8_t(b[at + 2])) << 16) | (std::uint32_t(std::uint8_t(b[at + 3])) << 24);
}
std::uint16_t get_u16(std::string_view b, std::size_t at) {
  return static_cast<std::uint16_t>(std::uint8_t(b[at]) | (std::uint8_t(b[at + 1]) << 8));
}
}  // namespace

std::string encode_wav_pcm16(const AudioBuffer& audio) {
  const std::uint32_t data_bytes = static_cast<std::uint32_t>(audio.samples.size() * 2);
  std::string out;
  out.reserve(44 + data_bytes);
  out += "RIFF";
  put_u32(out, 36 + data_bytes);
  out += "WAVEfmt ";
  put_u32(out, 16);
  put_u16(out, 1);  // PCM
  put_u16(out, 1);  // mono
  put_u32(out, static_cast<std::uint32_t>(audio.sample_rate));
  put_u32(out, static_cast<std::uint32_t>(audio.sample_rate) * 2);
  put_u16(out, 2);
  put_u16(out, 16);
  out += "data";
  put_u32(out, data_bytes);
  for (float s : audio.samples) {
    const float c = std::clamp(s, -1.0f, 1.0f);
    const auto v = static_cast<std::int16_t>(std::lround(c * 32767.0f));
    put_u16(out, static_cast<std::uint16_t>(v));
  }
  return out;
}

Expected<AudioBuffer, std::string> decode_wav(std::string_view b) {
  if (b.size() < 12 || b.substr(0, 4) != "RIFF" || b.substr(8, 4) != "WAVE") return unexpected(std::string("not a WAV file"));
  std::uint16_t format = 0, channels = 0, bits = 0;
  std::uint32_t rate = 0;
  bool have_fmt = false;
  std::string_view data;
  for (std::size_t at = 12; at + 8 <= b.size();) {
    const std::string_view id = b.substr(at, 4);
    const std::uint32_t size = get_u32(b, at + 4);
    const std::size_t body = at + 8;
    if (body + size > b.size() && id != "data") return unexpected(std::string("truncated WAV chunk"));
    if (id == "fmt ") {
      if (size < 16) return unexpected(std::string("bad fmt chunk"));
      format = get_u16(b, body);
      channels = get_u16(b, body + 2);
      rate = get_u32(b, body + 4);
      bits = get_u16(b, body + 14);
      if (format == 0xFFFE && size >= 26) format = get_u16(b, body + 24);  // WAVE_FORMAT_EXTENSIBLE sub-format
      have_fmt = true;
    } else if (id == "data") {
      data = b.substr(body, std::min<std::size_t>(size, b.size() - body));
      break;
    }
    at = body + size + (size & 1);
  }
  if (!have_fmt) return unexpected(std::string("WAV without fmt chunk"));
  if (channels == 0 || rate == 0) return unexpected(std::string("bad WAV format"));
  const bool pcm = format == 1 && (bits == 16 || bits == 24 || bits == 32);
  const bool flt = format == 3 && bits == 32;
  if (!pcm && !flt) return unexpected("unsupported WAV encoding (format " + std::to_string(format) + ", " + std::to_string(bits) + " bits)");
  const std::size_t frame_bytes = static_cast<std::size_t>(bits / 8) * channels;
  const std::size_t frames = data.size() / frame_bytes;
  AudioBuffer out;
  out.sample_rate = static_cast<int>(rate);
  out.samples.resize(frames);
  for (std::size_t f = 0; f < frames; ++f) {
    double sum = 0;
    for (std::size_t c = 0; c < channels; ++c) {
      const std::size_t at = f * frame_bytes + c * (bits / 8);
      double v = 0;
      if (flt) {
        float x;
        std::memcpy(&x, data.data() + at, 4);
        v = x;
      } else if (bits == 16) {
        v = static_cast<std::int16_t>(get_u16(data, at)) / 32768.0;
      } else if (bits == 24) {
        std::int32_t x = std::int32_t(std::uint8_t(data[at])) | (std::int32_t(std::uint8_t(data[at + 1])) << 8) |
                         (std::int32_t(std::int8_t(data[at + 2])) << 16);
        v = x / 8388608.0;
      } else {
        v = static_cast<std::int32_t>(get_u32(data, at)) / 2147483648.0;
      }
      sum += v;
    }
    out.samples[f] = static_cast<float>(sum / channels);
  }
  return out;
}

}  // namespace ulana
