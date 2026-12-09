// MicSession with FakeMic-like ring feeding and FakeClock: the MicSession states
// (cancel within 200 ms with no line; open mic paused while the text box is open,
// while ULANA speaks unless listen_while_speaking, and while muted).
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "core/stt/mic_session.hpp"

using namespace ulana;
using namespace std::chrono_literals;
using S = MicSession::State;

namespace {
struct Rig {
  FakeClock clock;
  SpscRing<float> ring{16000 * 10};
  MicSession mic{clock, ring};
  VadSettings vad;

  explicit Rig(InputMode mode = InputMode::PushToTalk, bool listen_while_speaking = false) {
    vad.listen_timeout_s = 0;
    mic.configure(mode, vad, listen_while_speaking, true);
    mic.set_available(true);
  }
  void push(double seconds, double db) {
    const double amp = db <= -100 ? 0 : std::pow(10.0, db / 20.0) * std::sqrt(2.0);
    for (int i = 0; i < static_cast<int>(seconds * 16000); ++i) ring.push(static_cast<float>(amp * std::sin(i * 0.12)));
  }
  // Pushes audio in 20 ms steps while time passes, polling like the App does.
  MicSession::Output speak(double seconds, double db) {
    MicSession::Output last;
    for (int i = 0; i < static_cast<int>(seconds * 50); ++i) {
      push(0.02, db);
      clock.advance(20ms);
      auto o = mic.poll();
      if (o.utterance) last = std::move(o);
      last.no_input_sound = last.no_input_sound || o.no_input_sound;
    }
    return last;
  }
};
}  // namespace

TEST_CASE("push-to-talk: idle -> recording -> 200 ms tail -> recognising -> idle") {
  Rig r;
  REQUIRE(r.mic.state() == S::Idle);
  REQUIRE(r.mic.indicator() == MicIndicator::Off);
  r.mic.start_recording();
  REQUIRE(r.mic.state() == S::Capturing);
  REQUIRE(r.mic.indicator() == MicIndicator::Recording);
  r.speak(1.0, -20);
  r.mic.stop_recording();
  auto o = r.speak(0.1, -20);
  REQUIRE_FALSE(o.utterance);  // the 200 ms tail is still recorded
  o = r.speak(0.15, -100);
  REQUIRE(o.utterance);
  REQUIRE(o.utterance->duration_s() >= 1.19);  // 1 s of speech + the 200 ms tail
  REQUIRE(r.mic.state() == S::Recognizing);
  REQUIRE(r.mic.indicator() == MicIndicator::Recognizing);
  r.mic.recognition_finished();
  REQUIRE(r.mic.state() == S::Idle);
}

TEST_CASE("push-to-talk: audio from before the press is not part of the line") {
  Rig r;
  r.push(2.0, -10);  // the mic was open, someone talked before the press
  r.mic.start_recording();
  r.speak(0.5, -100);
  r.mic.stop_recording();
  auto o = r.speak(0.3, -100);
  REQUIRE(o.utterance);
  float peak = 0;
  for (float s : o.utterance->samples) peak = std::max(peak, std::abs(s));
  REQUIRE(peak == 0.0f);
}

TEST_CASE("open mic: listening -> capturing -> recognising, no key press") {
  Rig r(InputMode::OpenMic);
  REQUIRE(r.mic.state() == S::Listening);
  REQUIRE(r.mic.indicator() == MicIndicator::Listening);
  r.speak(0.5, -100);
  r.speak(0.5, -20);
  REQUIRE(r.mic.state() == S::Capturing);
  auto o = r.speak(1.2, -100);
  REQUIRE(o.utterance);
  REQUIRE(r.mic.state() == S::Recognizing);
  r.mic.recognition_finished();
  REQUIRE(r.mic.state() == S::Listening);
}

TEST_CASE("cancel drops the line at once") {
  Rig r;
  r.mic.start_recording();
  r.speak(0.8, -20);
  r.mic.cancel();
  REQUIRE(r.mic.state() == S::Idle);
  r.mic.stop_recording();  // the release arrives after the cancel: nothing happens
  auto o = r.speak(0.5, -20);
  REQUIRE_FALSE(o.utterance);

  Rig open(InputMode::OpenMic);
  open.speak(0.5, -20);
  REQUIRE(open.mic.state() == S::Capturing);
  open.mic.cancel();
  REQUIRE(open.mic.state() == S::Listening);
  auto o2 = open.speak(1.2, -100);
  REQUIRE_FALSE(o2.utterance);  // the half sentence never comes out
}

TEST_CASE("open mic pauses while the text box is open and resumes after") {
  Rig r(InputMode::OpenMic);
  r.mic.set_textbox_open(true);
  REQUIRE(r.mic.state() == S::Paused);
  auto o = r.speak(2.0, -20);
  REQUIRE_FALSE(o.utterance);
  r.mic.set_textbox_open(false);
  REQUIRE(r.mic.state() == S::Listening);
}

TEST_CASE("open mic pauses while ULANA speaks, unless listen_while_speaking") {
  Rig r(InputMode::OpenMic);
  r.mic.set_voices_speaking(true);
  REQUIRE(r.mic.state() == S::Paused);
  REQUIRE_FALSE(r.speak(2.0, -20).utterance);
  r.mic.set_voices_speaking(false);
  REQUIRE(r.mic.state() == S::Listening);

  Rig proactive(InputMode::OpenMic, /*listen_while_speaking=*/true);
  proactive.mic.set_voices_speaking(true);
  REQUIRE(proactive.mic.state() == S::Listening);
}

TEST_CASE("open mic: Talk mutes and unmutes") {
  Rig r(InputMode::OpenMic);
  r.mic.toggle_mute();
  REQUIRE(r.mic.state() == S::Muted);
  REQUIRE(r.mic.indicator() == MicIndicator::Muted);
  REQUIRE_FALSE(r.speak(2.0, -20).utterance);
  r.mic.toggle_mute();
  REQUIRE(r.mic.state() == S::Listening);
}

TEST_CASE("listen timeout: stops listening and asks for the no-input sound") {
  Rig r(InputMode::OpenMic);
  r.vad.listen_timeout_s = 1.0;
  r.mic.configure(InputMode::OpenMic, r.vad, false, true);
  auto o = r.speak(1.2, -100);
  REQUIRE(o.no_input_sound);
  REQUIRE(r.mic.state() == S::Muted);
}

TEST_CASE("type only or no microphone: off") {
  Rig r(InputMode::TypeOnly);
  REQUIRE(r.mic.state() == S::Off);
  Rig none;
  none.mic.set_available(false);
  REQUIRE(none.mic.state() == S::Off);
  none.mic.start_recording();
  REQUIRE(none.mic.state() == S::Off);
}

TEST_CASE("a too short press is ignored silently") {
  Rig r;
  r.mic.start_recording();
  r.speak(0.06, -20);
  r.mic.stop_recording();
  auto o = r.speak(0.3, -100);
  REQUIRE_FALSE(o.utterance);
  REQUIRE(r.mic.state() == S::Idle);
}

TEST_CASE("deadline asks for polling while listening or recording") {
  Rig r(InputMode::OpenMic);
  REQUIRE(r.mic.deadline());
  Rig ptt;
  REQUIRE_FALSE(ptt.mic.deadline());
}
