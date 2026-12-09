// Decoding voice clips with miniaudio.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <sstream>

#include "engine_test_support.hpp"
#include "engines/audio_decode.hpp"

using namespace ulana;

namespace {
std::string read_file(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
}  // namespace

TEST_CASE("a 24 kHz mono WAV decodes to 24 kHz mono", "[engines]") {
  auto a = engines::decode_audio(read_file(std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio/tone_24k_mono_2s.wav"), 24000);
  REQUIRE(a);
  REQUIRE(a->sample_rate == 24000);
  REQUIRE(a->samples.size() == 48000);
}

TEST_CASE("a 44.1 kHz stereo WAV is mixed down and resampled", "[engines]") {
  auto a = engines::decode_audio(read_file(std::filesystem::path(ULANA_TEST_DATA_DIR) / "audio/tone_44k_stereo_2s.wav"), 24000);
  REQUIRE(a);
  REQUIRE(a->sample_rate == 24000);
  REQUIRE(std::abs(static_cast<long>(a->samples.size()) - 48000) < 100);
  double peak = 0;
  for (float s : a->samples) peak = std::max(peak, static_cast<double>(std::abs(s)));
  REQUIRE(peak > 0.3);
  REQUIRE(peak < 0.5);
}

TEST_CASE("garbage bytes are refused", "[engines]") {
  REQUIRE_FALSE(engines::decode_audio("not audio at all", 24000));
  REQUIRE_FALSE(engines::decode_audio("", 24000));
}
