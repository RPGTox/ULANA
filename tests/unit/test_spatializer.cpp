// PanningSpatializer golden gains over SpeakerPosition and every field of
// SpatialSettings (min_distance, max_distance, rolloff, min_volume, strength, rear_gain).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "core/audio/panning_spatializer.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;

namespace {
StereoGains g(std::optional<SpeakerPosition> p, SpatialSettings s = {}) { return PanningSpatializer().gains(p, s); }
}  // namespace

TEST_CASE("no position or (0,0,0): centered, full volume") {
  auto a = g(std::nullopt);
  REQUIRE(a.left == 1.0f);
  REQUIRE(a.right == 1.0f);
  auto b = g(SpeakerPosition{0, 0, 0});
  REQUIRE(b.left == 1.0f);
}

TEST_CASE("left, right, front at the full-volume distance") {
  auto right = g(SpeakerPosition{1, 0, 0});
  REQUIRE_THAT(right.left, WithinAbs(0.0, 1e-5));
  REQUIRE_THAT(right.right, WithinAbs(std::sqrt(2.0), 1e-5));
  auto left = g(SpeakerPosition{-1, 0, 0});
  REQUIRE_THAT(left.left, WithinAbs(std::sqrt(2.0), 1e-5));
  REQUIRE_THAT(left.right, WithinAbs(0.0, 1e-5));
  auto front = g(SpeakerPosition{0, 0, 1});
  REQUIRE_THAT(front.left, WithinAbs(1.0, 1e-5));
  REQUIRE_THAT(front.right, WithinAbs(1.0, 1e-5));
  auto diag = g(SpeakerPosition{0.5f, 0, 0.5f});  // 45 degrees right: louder right
  REQUIRE(diag.right > diag.left);
}

TEST_CASE("behind: rear_gain, still on the right side when to the right") {
  SpatialSettings s;
  s.rear_gain = 0.8f;
  auto back = g(SpeakerPosition{0, 0, -1}, s);
  REQUIRE_THAT(back.left, WithinAbs(0.8, 1e-5));
  auto back_right = g(SpeakerPosition{0.5f, 0, -0.5f}, s);
  REQUIRE(back_right.right > back_right.left);
}

TEST_CASE("distance: inverse with rolloff, held at max_distance, never below min_volume") {
  SpatialSettings s;
  s.min_distance = 1;
  s.max_distance = 30;
  s.rolloff = 1;
  s.min_volume = 0.05f;
  REQUIRE_THAT(g(SpeakerPosition{0, 0, 2}, s).left, WithinAbs(0.5, 1e-5));
  REQUIRE_THAT(g(SpeakerPosition{0, 0, 10}, s).left, WithinAbs(0.1, 1e-5));
  const float at_max = g(SpeakerPosition{0, 0, 30}, s).left;
  REQUIRE_THAT(g(SpeakerPosition{0, 0, 100}, s).left, WithinAbs(at_max, 1e-6));  // held beyond max
  s.min_volume = 0.25f;
  REQUIRE_THAT(g(SpeakerPosition{0, 0, 100}, s).left, WithinAbs(0.25, 1e-6));  // far voices stay audible
  s.rolloff = 0;
  REQUIRE_THAT(g(SpeakerPosition{0, 0, 20}, s).left, WithinAbs(1.0, 1e-6));  // no fading
}

TEST_CASE("spatial strength: 0 = centered, 1 = full") {
  SpatialSettings s;
  s.strength = 0;
  auto c = g(SpeakerPosition{1, 0, 0}, s);
  REQUIRE_THAT(c.left, WithinAbs(c.right, 1e-6));
  s.strength = 0.5f;
  auto half = g(SpeakerPosition{1, 0, 0}, s);
  REQUIRE(half.right > half.left);
  REQUIRE(half.left > 0.1f);
}

TEST_CASE("spatial audio off: centered full volume") {
  SpatialSettings s;
  s.enabled = false;
  auto a = g(SpeakerPosition{5, 0, -5}, s);
  REQUIRE(a.left == 1.0f);
  REQUIRE(a.right == 1.0f);
}
