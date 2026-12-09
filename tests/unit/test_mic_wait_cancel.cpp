// Cancelling a wait for the mic: a start or
// an end cancels any wait for the mic at once; a cancel while nothing waits does not cancel the next
// wait. ULANA's mic wait is the MicSession (cancel = no line) driven through IMicControl.
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "core/stt/mic_session.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using namespace std::chrono_literals;

TEST_CASE("a cancelled mic wait gives no line; a cancel while nothing waits does not cancel the next wait") {
  FakeClock clock;
  SpscRing<float> ring{16000 * 10};
  MicSession mic{clock, ring};
  VadSettings vad;
  vad.listen_timeout_s = 0;
  mic.configure(InputMode::PushToTalk, vad, false, true);
  mic.set_available(true);
  auto speak = [&](double seconds, double db) {
    MicSession::Output last;
    const double amp = db <= -100 ? 0 : std::pow(10.0, db / 20.0) * std::sqrt(2.0);
    for (int i = 0; i < static_cast<int>(seconds * 50); ++i) {
      for (int k = 0; k < 320; ++k) ring.push(static_cast<float>(amp * std::sin(k * 0.12)));
      clock.advance(20ms);
      auto o = mic.poll();
      if (o.utterance) last = std::move(o);
    }
    return last;
  };
  // A wait cancelled in the middle: no line.
  mic.start_recording();
  speak(0.5, -20);
  mic.cancel();
  mic.stop_recording();
  REQUIRE_FALSE(speak(0.5, -100).utterance);
  // A cancel while nothing waits, then a normal wait: the line comes.
  mic.cancel();
  mic.start_recording();
  speak(0.5, -20);
  mic.stop_recording();
  REQUIRE(speak(0.5, -100).utterance);
}

TEST_CASE("start and end requests cancel the mic wait at once") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  REQUIRE(r.mic.cancels == 1);
  r.post(ListenState{true});
  REQUIRE(r.overlay.statuses.back().status == Status::Listening);
  r.end();
  REQUIRE(r.mic.cancels == 2);
}

TEST_CASE("a start that has to wait for a summary still cancels the mic wait at once") {
  test::ConversationRig r;
  std::vector<std::function<void()>> jobs;
  ConversationDeps d{r.engine, r.llm, *r.sp.parts, r.tokens, r.profile, r.memory, r.summarizer, r.voice, r.overlay};
  d.mic = &r.mic;
  d.settings = [&r] { return r.st; };
  d.background = [&jobs](std::function<void()> j) { jobs.push_back(std::move(j)); };
  Conversation conv(std::move(d));
  r.engine.set_logic(&conv);
  r.st.player_speaks_first = true;
  r.start();
  r.end();
  const int before = r.mic.cancels;
  r.start();
  REQUIRE(r.engine.deferred_count() == 1);  // waits for the summary...
  REQUIRE(r.mic.cancels == before + 1);     // ...but the mic wait is cancelled now
  jobs.front()();
  r.engine.run_until_idle();
  r.engine.set_logic(r.conv.get());
}
