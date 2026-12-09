// Position updates are smoothed.
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "core/audio/fake_audio.hpp"
#include "core/audio/mixer.hpp"
#include "core/audio/panning_spatializer.hpp"

using namespace ulana;

TEST_CASE("a voice walking from left to right at 10 Hz updates never jumps") {
  Mixer m;
  m.set_smoothing_ms(50);
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const std::vector<float> line(48000 * 5, 0.5f);  // constant signal: the output follows the gains
  PanningSpatializer sp;
  SpatialSettings s;
  m.play(1, line.data(), line.size(), sp.gains(SpeakerPosition{-3, 0, 1}, s));
  float prev_l = -1, prev_r = -1;
  float max_step = 0;
  for (int step = 0; step <= 40; ++step) {  // 4 s, 10 updates per second
    const float x = -3.0f + 6.0f * static_cast<float>(step) / 40.0f;
    m.set_gains(1, sp.gains(SpeakerPosition{x, 0, 1}, s));
    const auto buf = out.pull(4800);
    for (std::size_t i = 0; i < buf.size(); i += 2) {
      if (prev_l >= 0) max_step = std::max({max_step, std::abs(buf[i] - prev_l), std::abs(buf[i + 1] - prev_r)});
      prev_l = buf[i];
      prev_r = buf[i + 1];
    }
  }
  // A 50 ms one-pole at 48 kHz moves at most ~0.04 % of the full range per sample: no click.
  REQUIRE(max_step < 0.002f);
  // It ended on the right.
  REQUIRE(prev_r > prev_l * 4);
}

TEST_CASE("a position update for a finished line is ignored") {
  Mixer m;
  FakeAudioOutput out;
  REQUIRE(out.open("", m));
  const std::vector<float> line(480, 0.5f);
  m.play(1, line.data(), line.size(), {1, 1});
  out.pull(1000);
  REQUIRE(m.set_gains(1, {0, 2}));
  out.pull(100);
  REQUIRE(m.playing() == 0);
}
