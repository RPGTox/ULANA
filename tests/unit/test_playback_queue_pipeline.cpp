// Pipelining: line n+1 is synthesised while line n plays
// (at most one synthesising), the gap between lines is VoiceLine.pause_after_s only,
// stop cancels the pending synthesis and drops queued lines.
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
  PlaybackQueue queue{clock, mixer, synth, {.default_voice = nullptr, .on_event = [this](const LineEvent& e) { events.push_back(e); }}};
  Rig() {
    REQUIRE(out.open("", mixer));
    queue.set_output_rate(out.sample_rate());
  }
  VoiceLine line(double pause = 0.3) {
    VoiceLine l;
    l.text = "x";
    l.voice = {"V", "D:/v.wav", VoiceSource::User};
    l.pause_after_s = pause;
    return l;
  }
  void run(int ms) {
    for (int i = 0; i < ms; ++i) {
      clock.advance(1ms);
      out.pull(48);
      queue.tick();
      // The synthesizer finishes any pending line within 50 ms of it being asked (faster than real time).
      if (!synth.pending.empty() && ++since_ >= 50) {
        synth.complete(1.0);
        since_ = 0;
      }
    }
  }
  int since_ = 0;
};
}  // namespace

TEST_CASE("one synthesis at a time, the next one while the current line plays") {
  Rig r;
  for (int i = 0; i < 5; ++i) r.queue.enqueue(r.line());
  REQUIRE(r.synth.pending.size() == 1);
  r.run(60);  // first line ready and playing; the second is being synthesised
  REQUIRE(r.queue.speaking());
  REQUIRE(r.synth.pending.size() == 1);
  REQUIRE(r.synth.requests == 2);
  r.run(100);  // second ready: nothing more is synthesised until it plays (prefetch 1)
  REQUIRE(r.synth.requests == 2);
}

TEST_CASE("5 lines follow each other with only the configured pause") {
  Rig r;
  for (int i = 0; i < 5; ++i) r.queue.enqueue(r.line(0.3));
  r.run(7000);
  std::vector<SteadyTime> starts, ends;
  for (const auto& e : r.events) {
    if (e.kind == LineEvent::Kind::Started) starts.push_back(e.at);
    if (e.kind == LineEvent::Kind::Finished) ends.push_back(e.at);
  }
  REQUIRE(starts.size() == 5);
  REQUIRE(ends.size() == 5);
  for (int i = 1; i < 5; ++i) {
    const auto gap = std::chrono::duration_cast<std::chrono::milliseconds>(starts[static_cast<std::size_t>(i)] - ends[static_cast<std::size_t>(i - 1)]);
    INFO(i << ": gap " << gap.count() << " ms");
    REQUIRE(gap.count() >= 299);
    REQUIRE(gap.count() <= 302);  // the pause only: synthesis is hidden
  }
  REQUIRE(r.queue.idle());
}

TEST_CASE("stop cancels the pending synthesis and drops the queue") {
  Rig r;
  for (int i = 0; i < 4; ++i) r.queue.enqueue(r.line());
  r.run(70);  // line 1 plays, line 2 is being synthesised
  REQUIRE(r.synth.pending.size() == 1);
  r.queue.stop_all();
  REQUIRE_FALSE(r.synth.cancelled.empty());
  r.run(50);
  REQUIRE(r.queue.idle());
  REQUIRE(r.mixer.playing() == 0);
}
