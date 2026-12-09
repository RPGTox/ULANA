// WAV read/write (AudioBuffer.samples, AudioBuffer.sample_rate).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "core/audio/wav.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;

TEST_CASE("PCM16 mono round trip keeps the rate and the samples") {
  AudioBuffer a;
  a.sample_rate = 24000;
  for (int i = 0; i < 2400; ++i) a.samples.push_back(0.5f * std::sin(i * 0.05f));
  const std::string bytes = encode_wav_pcm16(a);
  REQUIRE(bytes.size() == 44 + 2 * 2400);
  auto back = decode_wav(bytes);
  REQUIRE(back);
  REQUIRE(back->sample_rate == 24000);
  REQUIRE(back->samples.size() == 2400);
  for (std::size_t i = 0; i < a.samples.size(); i += 97) REQUIRE_THAT(back->samples[i], WithinAbs(a.samples[i], 1e-4));
}

TEST_CASE("samples outside -1..1 are clamped on write") {
  AudioBuffer a;
  a.samples = {2.0f, -3.0f, 0.0f};
  auto back = decode_wav(encode_wav_pcm16(a));
  REQUIRE(back);
  REQUIRE_THAT(back->samples[0], WithinAbs(32767.0 / 32768.0, 1e-6));
  REQUIRE_THAT(back->samples[1], WithinAbs(-32767.0 / 32768.0, 1e-6));
}

TEST_CASE("a stereo float WAV is mixed down to mono") {
  // Hand-built float32 stereo WAV with one frame (0.5, -0.25).
  std::string w = "RIFF";
  auto u32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) w += char((v >> (8 * i)) & 0xFF); };
  auto u16 = [&](std::uint16_t v) { w += char(v & 0xFF); w += char(v >> 8); };
  u32(36 + 8);
  w += "WAVEfmt ";
  u32(16); u16(3); u16(2); u32(48000); u32(48000 * 8); u16(8); u16(32);
  w += "data";
  u32(8);
  float l = 0.5f, r = -0.25f;
  w.append(reinterpret_cast<const char*>(&l), 4);
  w.append(reinterpret_cast<const char*>(&r), 4);
  auto a = decode_wav(w);
  REQUIRE(a);
  REQUIRE(a->sample_rate == 48000);
  REQUIRE(a->samples.size() == 1);
  REQUIRE_THAT(a->samples[0], WithinAbs(0.125, 1e-6));
}

TEST_CASE("malformed WAV files are refused with a reason") {
  REQUIRE_FALSE(decode_wav("hello"));
  REQUIRE_FALSE(decode_wav(std::string("RIFF\0\0\0\0WAVE", 12)));
  auto r = decode_wav(std::string("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x02\0\x01\0\x40\x1f\0\0\0\0\0\0\x02\0\x04\0", 36));
  REQUIRE_FALSE(r);
  REQUIRE(r.error().find("unsupported") != std::string::npos);
}
