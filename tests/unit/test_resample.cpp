// Resampler and clip rules.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "core/audio/clip_rules.hpp"
#include "core/audio/resample.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;

namespace {
AudioBuffer tone(int rate, double freq, double seconds, float amp = 0.5f) {
  AudioBuffer a;
  a.sample_rate = rate;
  const auto n = static_cast<std::size_t>(rate * seconds);
  for (std::size_t i = 0; i < n; ++i) a.samples.push_back(amp * static_cast<float>(std::sin(2 * 3.14159265358979 * freq * i / rate)));
  return a;
}
double rms(const AudioBuffer& a, std::size_t from, std::size_t to) {
  double s = 0;
  for (std::size_t i = from; i < to; ++i) s += a.samples[i] * a.samples[i];
  return std::sqrt(s / static_cast<double>(to - from));
}
}  // namespace

TEST_CASE("24 kHz to 48 kHz keeps length, level and the waveform") {
  const auto in = tone(24000, 440, 0.5);
  const auto out = resample(in, 48000);
  REQUIRE(out.sample_rate == 48000);
  REQUIRE(out.samples.size() == in.samples.size() * 2);
  REQUIRE_THAT(rms(out, 1000, out.samples.size() - 1000), WithinAbs(rms(in, 500, in.samples.size() - 500), 0.005));
  // A sample at an even output index equals the input sample (same instant).
  REQUIRE_THAT(out.samples[2000], WithinAbs(in.samples[1000], 0.01));
}

TEST_CASE("24 kHz to 44.1 kHz and down to 16 kHz") {
  const auto in = tone(24000, 300, 0.5);
  const auto up = resample(in, 44100);
  REQUIRE(up.samples.size() == 22050);
  REQUIRE_THAT(rms(up, 1000, 21000), WithinAbs(0.5 / std::sqrt(2.0), 0.01));
  const auto down = resample(in, 16000);
  REQUIRE(down.samples.size() == 8000);
  REQUIRE_THAT(rms(down, 500, 7500), WithinAbs(0.5 / std::sqrt(2.0), 0.01));
}

TEST_CASE("downsampling removes content above the new Nyquist frequency") {
  const auto in = tone(48000, 11000, 0.5);  // above 8 kHz (Nyquist of 16 kHz)
  const auto out = resample(in, 16000);
  REQUIRE(rms(out, 500, out.samples.size() - 500) < 0.05);
}

TEST_CASE("same rate returns the input") {
  const auto in = tone(24000, 440, 0.1);
  const auto out = resample(in, 24000);
  REQUIRE(out.samples == in.samples);
}

TEST_CASE("clip duration rules") {
  REQUIRE_FALSE(check_clip_duration(1.0).ok);
  REQUIRE(check_clip_duration(5.0).ok);
  REQUIRE_FALSE(check_clip_duration(5.0).warn);
  REQUIRE(check_clip_duration(45.0).ok);
  REQUIRE(check_clip_duration(45.0).warn);
  REQUIRE_FALSE(check_clip_duration(61.0).ok);
}
