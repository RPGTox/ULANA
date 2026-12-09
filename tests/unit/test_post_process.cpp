// post-processing, PostProcessSettings (trim_threshold_db, lead_in_s, tail_s,
// target_rms_db, max_gain_db, limiter_knee_db, fade_ms).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "core/audio/post_process.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;

namespace {
constexpr int kRate = 24000;
// `silence_before` s of silence, `speech` s of a 220 Hz tone at `db` dBFS RMS, `silence_after` s.
AudioBuffer line(double silence_before, double speech, double silence_after, double db) {
  AudioBuffer a;
  a.sample_rate = kRate;
  const double amp = std::pow(10.0, db / 20.0) * std::sqrt(2.0);
  a.samples.assign(static_cast<std::size_t>(silence_before * kRate), 0.0f);
  for (int i = 0; i < static_cast<int>(speech * kRate); ++i)
    a.samples.push_back(static_cast<float>(amp * std::sin(2 * 3.14159265358979 * 220 * i / kRate)));
  a.samples.insert(a.samples.end(), static_cast<std::size_t>(silence_after * kRate), 0.0f);
  return a;
}
std::size_t first_loud(const AudioBuffer& a, float level = 0.01f) {
  for (std::size_t i = 0; i < a.samples.size(); ++i)
    if (std::abs(a.samples[i]) > level) return i;
  return a.samples.size();
}
}  // namespace

TEST_CASE("leading and trailing silence are trimmed to the lead-in and the tail") {
  const auto r = post_process(line(0.5, 1.0, 0.7, -20), PostProcessSettings{});
  // 0.10 s lead-in + 1.0 s speech + 0.02 s tail (frame granularity 10 ms).
  REQUIRE_THAT(r.audio.duration_s(), WithinAbs(1.12, 0.011));
  REQUIRE_THAT(static_cast<double>(first_loud(r.audio)) / kRate, WithinAbs(0.10, 0.011));
}

TEST_CASE("lead-in and tail follow their settings") {
  PostProcessSettings s;
  s.lead_in_s = 0.25;
  s.tail_s = 0.2;
  const auto r = post_process(line(0.5, 1.0, 0.7, -20), s);
  REQUIRE_THAT(r.audio.duration_s(), WithinAbs(1.45, 0.011));
}

TEST_CASE("speech starting 23 ms in is padded, never cut (Qwen3-TTS)") {
  const auto in = line(0.023, 1.0, 0.1, -20);
  const auto r = post_process(in, PostProcessSettings{});
  REQUIRE_THAT(static_cast<double>(first_loud(r.audio)) / kRate, WithinAbs(0.10, 0.011));
  // All the speech is there: 0.1 s lead-in + 1 s speech + tail.
  REQUIRE(r.audio.duration_s() >= 1.10);
}

TEST_CASE("quiet and loud lines land on the target loudness") {
  for (double db : {-40.0, -30.0, -12.0, -6.0}) {
    INFO(db);
    const auto r = post_process(line(0.2, 1.5, 0.2, db), PostProcessSettings{});
    const std::size_t a = static_cast<std::size_t>(0.15 * kRate), b = r.audio.samples.size() - static_cast<std::size_t>(0.05 * kRate);
    REQUIRE_THAT(rms_db(r.audio, a, b), WithinAbs(-18.0, 0.5));
  }
}

TEST_CASE("pauses inside the line do not change the measured loudness") {
  auto in = line(0.1, 0.5, 0.0, -30);
  const auto second = line(0.8, 0.5, 0.1, -30);  // long pause, then speech again
  in.samples.insert(in.samples.end(), second.samples.begin(), second.samples.end());
  const auto r = post_process(in, PostProcessSettings{});
  REQUIRE_THAT(r.speech_rms_db, WithinAbs(-30.0, 0.5));
  REQUIRE_THAT(r.gain_db, WithinAbs(12.0, 0.5));
}

TEST_CASE("gain is capped by max_gain_db") {
  const auto r = post_process(line(0.1, 1.0, 0.1, -40), PostProcessSettings{.max_gain_db = 6});
  REQUIRE_THAT(r.gain_db, WithinAbs(6.0, 1e-9));
}

TEST_CASE("the soft limiter never lets a sample reach full scale") {
  PostProcessSettings s;
  s.target_rms_db = -3;  // forces peaks well above the knee
  const auto r = post_process(line(0.1, 1.0, 0.1, -20), s);
  float peak = 0;
  for (float x : r.audio.samples) peak = std::max(peak, std::abs(x));
  REQUIRE(peak <= 1.0f);
  REQUIRE(peak > std::pow(10.0f, -1.0f / 20.0f));  // above the knee: limiting happened, softly
}

TEST_CASE("fades at both ends start and end at silence") {
  const auto r = post_process(line(0.0, 1.0, 0.0, -10), PostProcessSettings{.lead_in_s = 0, .tail_s = 0});
  REQUIRE(std::abs(r.audio.samples.front()) < 1e-6f);
  REQUIRE(std::abs(r.audio.samples.back()) < 0.05f);
}

TEST_CASE("a line with no speech becomes empty (skipped)") {
  const auto r = post_process(line(1.0, 0.0, 0.0, -20), PostProcessSettings{});
  REQUIRE(r.audio.empty());
  AudioBuffer noise;
  noise.samples.assign(24000, 0.001f);  // -60 dBFS, under the -45 dB threshold
  REQUIRE(post_process(noise, PostProcessSettings{}).audio.empty());
}
