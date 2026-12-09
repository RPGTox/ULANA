// Vad with synthetic frames, every field of VadSettings (audio_threshold_db,
// start_ms, pre_roll_ms, pause_threshold_s, min_speech_s, max_utterance_s, listen_timeout_s).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "core/stt/vad.hpp"

using namespace ulana;
using Catch::Matchers::WithinAbs;
using K = Vad::Event::Kind;

namespace {
constexpr int kRate = 16000;
std::vector<float> tone(double seconds, double db) {
  const double amp = std::pow(10.0, db / 20.0) * std::sqrt(2.0);
  std::vector<float> v(static_cast<std::size_t>(seconds * kRate));
  for (std::size_t i = 0; i < v.size(); ++i) v[i] = static_cast<float>(amp * std::sin(2 * 3.14159265 * 300 * static_cast<double>(i) / kRate));
  return v;
}
std::vector<float> silence(double seconds) { return std::vector<float>(static_cast<std::size_t>(seconds * kRate), 0.0f); }
std::vector<Vad::Event> feed(Vad& v, const std::vector<float>& s) { return v.feed(s.data(), s.size()); }
int count(const std::vector<Vad::Event>& ev, K k) {
  int n = 0;
  for (const auto& e : ev) n += e.kind == k ? 1 : 0;
  return n;
}
}  // namespace

TEST_CASE("speech above the threshold starts, a pause ends the sentence") {
  Vad v;
  auto ev = feed(v, silence(1.0));
  REQUIRE(ev.empty());
  ev = feed(v, tone(1.5, -20));
  REQUIRE(count(ev, K::SpeechStarted) == 1);
  REQUIRE(v.state() == Vad::State::Capturing);
  ev = feed(v, silence(0.9));
  REQUIRE(ev.empty());  // pause shorter than 1.0 s: same sentence
  ev = feed(v, silence(0.2));
  REQUIRE(count(ev, K::Utterance) == 1);
  const auto& u = ev.back();
  // pre-roll 0.3 s + 1.5 s speech + 0.2 s of the pause kept.
  REQUIRE_THAT(u.audio.duration_s(), WithinAbs(2.0, 0.08));
  REQUIRE_THAT(u.speech_s, WithinAbs(1.5, 0.05));
  REQUIRE(v.state() == Vad::State::Listening);
}

TEST_CASE("noise below the threshold never starts a sentence") {
  Vad v(VadSettings{.listen_timeout_s = 0});
  for (int i = 0; i < 60; ++i) REQUIRE(feed(v, tone(1.0, -50)).empty());
  REQUIRE(v.state() == Vad::State::Listening);
}

TEST_CASE("a click shorter than start_ms does not start a sentence") {
  Vad v(VadSettings{.start_ms = 60});
  auto click = tone(0.04, -10);  // 2 frames
  auto ev = feed(v, click);
  ev = feed(v, silence(0.5));
  REQUIRE(count(ev, K::SpeechStarted) == 0);
}

TEST_CASE("less than min_speech_s of speech is discarded") {
  Vad v(VadSettings{.min_speech_s = 0.3});
  feed(v, tone(0.2, -20));
  auto ev = feed(v, silence(1.2));
  REQUIRE(count(ev, K::Discarded) == 1);
  REQUIRE(count(ev, K::Utterance) == 0);
}

TEST_CASE("a sentence longer than max_utterance_s is cut and recognised") {
  Vad v(VadSettings{.max_utterance_s = 3.0});
  auto ev = feed(v, tone(5.0, -20));
  REQUIRE(count(ev, K::Utterance) == 1);
  REQUIRE(ev.back().audio.duration_s() <= 3.0 + 1e-6);
}

TEST_CASE("nothing said until listen_timeout_s: timed out; 0 = never") {
  Vad v(VadSettings{.listen_timeout_s = 2.0});
  auto ev = feed(v, silence(1.9));
  REQUIRE(ev.empty());
  ev = feed(v, silence(0.2));
  REQUIRE(count(ev, K::TimedOut) == 1);
  REQUIRE(v.state() == Vad::State::TimedOut);
  REQUIRE(feed(v, tone(1.0, -10)).empty());  // stays stopped until reset
  v.reset();
  REQUIRE(count(feed(v, tone(0.5, -10)), K::SpeechStarted) == 1);
}

TEST_CASE("the pre-roll keeps the sound just before the start") {
  Vad v(VadSettings{.pre_roll_ms = 300});
  feed(v, silence(2.0));
  auto quiet = tone(0.3, -50);  // soft onset below the threshold
  feed(v, quiet);
  feed(v, tone(1.0, -20));
  auto ev = feed(v, silence(1.2));
  REQUIRE(count(ev, K::Utterance) == 1);
  // The first 0.3 s of the utterance is the soft onset (non-zero, below the threshold).
  const auto& a = ev.back().audio;
  double early = 0;
  for (int i = 0; i < 4000; ++i) early = std::max(early, static_cast<double>(std::abs(a.samples[static_cast<std::size_t>(i)])));
  REQUIRE(early > 0.001);
  REQUIRE(early < 0.02);
}

TEST_CASE("push-to-talk records everything between press and release") {
  Vad v;
  v.begin_manual();
  feed(v, silence(0.2));
  feed(v, tone(1.0, -20));
  feed(v, silence(0.3));
  auto ev = v.end_manual();
  REQUIRE(count(ev, K::Utterance) == 1);
  REQUIRE_THAT(ev.back().audio.duration_s(), WithinAbs(1.5, 0.021));
}

TEST_CASE("push-to-talk released after less than min_speech_s is ignored") {
  Vad v;
  v.begin_manual();
  feed(v, tone(0.2, -20));
  auto ev = v.end_manual();
  REQUIRE(count(ev, K::Discarded) == 1);
}

TEST_CASE("push-to-talk held longer than max_utterance_s is cut") {
  Vad v(VadSettings{.max_utterance_s = 2.0});
  v.begin_manual();
  auto ev = feed(v, tone(3.0, -20));
  REQUIRE(count(ev, K::Utterance) == 1);
  REQUIRE(ev.back().audio.duration_s() <= 2.0 + 1e-6);
}
