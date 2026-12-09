// PlaybackQueue basic states (VoiceLine states, VoiceLine.pause_after_s; retry with the default voice).
#include <catch2/catch_test_macros.hpp>

#include "core/audio/fake_audio.hpp"
#include "core/audio/playback_queue.hpp"
#include "fake_line_synth.hpp"

using namespace ulana;
using namespace std::chrono_literals;

namespace {
struct Rig {
  FakeClock clock;
  Mixer mixer;
  FakeAudioOutput out;
  test::FakeLineSynth synth;
  std::vector<LineEvent> events;
  std::vector<std::string> notices;
  std::optional<VoiceRef> default_voice = VoiceRef{"MaleDefault", "D:/v/MaleDefault.wav", VoiceSource::User};
  PlaybackQueue queue;

  Rig()
      : queue(clock, mixer, synth,
              {.default_voice = [this](const VoiceLine&) { return default_voice; },
               .on_event = [this](const LineEvent& e) { events.push_back(e); },
               .notify = [this](const std::string& t) { notices.push_back(t); },
               .gains = nullptr}) {
    REQUIRE(out.open("", mixer));
    queue.set_output_rate(out.sample_rate());
  }
  VoiceLine line(std::string text, double pause = 0.3) {
    VoiceLine l;
    l.text = std::move(text);
    l.voice = {"Astarion", "D:/v/Astarion.wav", VoiceSource::User};
    l.pause_after_s = pause;
    return l;
  }
  // Advances time by `ms`, rendering the audio that time represents, then ticks the queue.
  void run(int ms) {
    for (int i = 0; i < ms; ++i) {
      clock.advance(1ms);
      out.pull(out.sample_rate() / 1000);
      queue.tick();
    }
  }
  int count(LineEvent::Kind k) const {
    int n = 0;
    for (const auto& e : events) n += e.kind == k ? 1 : 0;
    return n;
  }
};
}  // namespace

TEST_CASE("a line goes queued -> synthesizing -> ready -> playing -> finished") {
  Rig r;
  const auto id = r.queue.enqueue(r.line("Hello."));
  REQUIRE(r.queue.state(id) == LineState::Synthesizing);
  REQUIRE(r.synth.pending.size() == 1);
  REQUIRE(r.synth.pending.front().request.target_rate == 48000);
  r.synth.complete(0.2);
  REQUIRE(r.queue.state(id) == LineState::Playing);
  REQUIRE(r.count(LineEvent::Kind::Started) == 1);
  REQUIRE(r.events.back().duration_s == 0.2);
  REQUIRE(r.queue.speaking());
  r.run(250);
  REQUIRE(r.count(LineEvent::Kind::Finished) == 1);
  REQUIRE_FALSE(r.events.back().interrupted);
  REQUIRE(r.queue.idle());
}

TEST_CASE("the pause after a line is honoured before the next one starts") {
  Rig r;
  const auto a = r.queue.enqueue(r.line("One.", 0.5));
  const auto b = r.queue.enqueue(r.line("Two."));
  r.synth.complete(0.1);  // a plays; b is synthesised meanwhile (prefetch)
  REQUIRE(r.synth.pending.size() == 1);
  r.synth.complete(0.1);
  REQUIRE(r.queue.state(b) == LineState::Ready);
  r.run(150);  // a finished at ~100 ms
  REQUIRE_FALSE(r.queue.state(a));
  REQUIRE(r.queue.state(b) == LineState::Ready);
  r.run(400);  // 450 ms after a's end: still in the pause
  REQUIRE(r.queue.state(b) == LineState::Ready);
  r.run(100);
  REQUIRE(r.queue.state(b) == LineState::Playing);
}

TEST_CASE("a failed synthesis is retried once with the default voice, with a notice") {
  Rig r;
  const auto id = r.queue.enqueue(r.line("Hi."));
  r.synth.fail(TtsError::Code::BadClip);
  REQUIRE(r.notices.size() == 1);
  REQUIRE(r.notices[0].find("'Astarion' could not be used") != std::string::npos);
  REQUIRE(r.synth.pending.front().request.voice.name == "MaleDefault");
  r.synth.fail(TtsError::Code::Internal);  // the default voice fails too: dropped
  REQUIRE_FALSE(r.queue.state(id));
  REQUIRE(r.count(LineEvent::Kind::Failed) == 1);
}

TEST_CASE("no retry when the failing voice is the default voice") {
  Rig r;
  r.default_voice = VoiceRef{"Astarion", "D:/v/Astarion.wav", VoiceSource::User};
  r.queue.enqueue(r.line("Hi."));
  r.synth.fail(TtsError::Code::BadClip);
  REQUIRE(r.synth.pending.empty());
  REQUIRE(r.count(LineEvent::Kind::Failed) == 1);
}

TEST_CASE("stop drops everything: playing line fades, pending synthesis cancelled") {
  Rig r;
  const auto a = r.queue.enqueue(r.line("One."));
  const auto b = r.queue.enqueue(r.line("Two."));
  r.queue.enqueue(r.line("Three."));
  r.synth.complete(2.0);  // a plays, b synthesises
  r.run(100);
  r.queue.stop_all();
  REQUIRE(r.synth.cancelled.size() == 1);
  REQUIRE_FALSE(r.queue.state(b));
  REQUIRE(r.queue.state(a) == LineState::Playing);  // fading out
  r.run(60);
  REQUIRE(r.queue.idle());
  REQUIRE(r.events.back().interrupted);
  REQUIRE(r.mixer.playing() == 0);
}

TEST_CASE("a line with nothing to say finishes without playing") {
  Rig r;
  const auto id = r.queue.enqueue(r.line("..."));
  r.synth.complete(0.0);
  REQUIRE_FALSE(r.queue.state(id));
  REQUIRE(r.count(LineEvent::Kind::Started) == 0);
}

TEST_CASE("next_deadline asks for a tick at the end of the playing line") {
  Rig r;
  r.queue.enqueue(r.line("One."));
  r.synth.complete(0.5);
  auto d = r.queue.next_deadline();
  REQUIRE(d);
  REQUIRE(*d <= r.clock.now() + 505ms);
}
