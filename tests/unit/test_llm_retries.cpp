// Retry and error policy.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/engine/engine.hpp"
#include "core/llm/fake_llm.hpp"
#include "core/llm/llm_session.hpp"

using namespace ulana;
using namespace ulana::llm;
using namespace std::chrono_literals;

namespace {
struct Rig {
  FakeClock clock;
  engine::Engine engine{clock, engine::Engine::Threading::Manual};
  FakeLlm fake;
  std::string text;
  std::optional<ReplyStream::Outcome> outcome;
  std::shared_ptr<ReplyStream> start(int retries = 2) {
    Request r;
    r.tag = "reply";
    return ReplyStream::start(engine, fake, r, retries, 2000ms,
                              {[this](const std::string& t) { text += t; }, [this](const ReplyStream::Outcome& o) { outcome = o; }});
  }
  void run(std::chrono::milliseconds advance = 0ms) {
    engine.run_until_idle();
    if (advance.count()) {
      clock.advance(advance);
      engine.run_until_idle();
    }
  }
};
Error err(Error::Code c, std::string d = "boom") { return Error{c, 0, std::move(d)}; }
}  // namespace

TEST_CASE("a reply that fails before any text is asked again after the wait, then succeeds") {
  Rig r;
  r.fake.script(FakeReply{{}, err(Error::Code::Network)}, "reply");
  r.fake.script(FakeReply{{}, err(Error::Code::Timeout, "no answer after 10 s")}, "reply");
  r.fake.say("Astarion: Hello.");
  auto s = r.start(2);
  r.run();
  REQUIRE_FALSE(r.outcome);
  REQUIRE(r.fake.request_count("reply") == 1);
  r.run(2000ms);
  REQUIRE(r.fake.request_count("reply") == 2);
  r.run(2000ms);
  REQUIRE(r.outcome);
  REQUIRE(r.outcome->kind == ReplyStream::Outcome::Kind::Ok);
  REQUIRE(r.outcome->attempts == 3);
  REQUIRE(r.text == "Astarion: Hello.");
}

TEST_CASE("retries are bounded by the setting") {
  Rig r;
  for (int i = 0; i < 5; ++i) r.fake.script(FakeReply{{}, err(Error::Code::Timeout)}, "reply");
  auto s = r.start(1);
  r.run();
  r.run(2000ms);
  REQUIRE(r.outcome);
  REQUIRE(r.outcome->kind == ReplyStream::Outcome::Kind::Failed);
  REQUIRE(r.outcome->attempts == 2);
  REQUIRE(r.outcome->error.code == Error::Code::Timeout);
}

TEST_CASE("a bad key is never retried") {
  Rig r;
  r.fake.script(FakeReply{{}, err(Error::Code::Auth, "HTTP 401: User not found.")}, "reply");
  auto s = r.start(3);
  r.run();
  REQUIRE(r.outcome);
  REQUIRE(r.outcome->kind == ReplyStream::Outcome::Kind::Failed);
  REQUIRE(r.outcome->attempts == 1);
  REQUIRE(r.fake.request_count() == 1);
}

TEST_CASE("a failure after the text started keeps the text and is not retried") {
  Rig r;
  r.fake.script(FakeReply{{"Astarion: Hel", "lo."}, err(Error::Code::Network), 1}, "reply");
  auto s = r.start(3);
  r.run();
  REQUIRE(r.outcome);
  REQUIRE(r.outcome->kind == ReplyStream::Outcome::Kind::Failed);
  REQUIRE(r.outcome->partial);
  REQUIRE(r.text == "Astarion: Hel");
  REQUIRE(r.fake.request_count() == 1);
}

TEST_CASE("cancel: no callback afterwards, no retry") {
  Rig r;
  r.fake.script(FakeReply{{}, err(Error::Code::Network)}, "reply");
  r.fake.say("late");
  auto s = r.start(2);
  r.run();
  s->cancel();
  r.run(5000ms);
  REQUIRE_FALSE(r.outcome);
  REQUIRE(r.fake.request_count() == 1);
  // Held stream cancelled midway: the rest never arrives.
  Rig h;
  h.fake.script(FakeReply{{"One. ", "Two."}, std::nullopt, 0, true}, "reply");
  auto s2 = h.start(0);
  h.fake.release(1);
  h.run();
  REQUIRE(h.text == "One. ");
  s2->cancel();
  h.fake.release();
  h.run();
  REQUIRE(h.text == "One. ");
  REQUIRE_FALSE(h.outcome);
}

TEST_CASE("summaries: 3 attempts on errors and on empty answers; a bad key stops at once") {
  FakeLlm fake;
  fake.script(FakeReply{{}, err(Error::Code::Network)}, "summary");
  fake.script(FakeReply{{"   "}, std::nullopt}, "summary");
  fake.script(FakeReply{{"TAV SAVED ASTARION."}, std::nullopt}, "summary");
  Request q;
  q.tag = "summary";
  auto out = complete_with_retries(fake, q, 3, 0ms, CancelToken{});
  REQUIRE(out);
  REQUIRE(*out == "TAV SAVED ASTARION.");
  REQUIRE(fake.request_count("summary") == 3);

  FakeLlm bad;
  bad.script(FakeReply{{}, err(Error::Code::Auth)}, "summary");
  REQUIRE_FALSE(complete_with_retries(bad, q, 3, 0ms, CancelToken{}));
  REQUIRE(bad.request_count() == 1);

  FakeLlm empty;
  for (int i = 0; i < 3; ++i) empty.script(FakeReply{{""}, std::nullopt}, "summary");
  auto e = complete_with_retries(empty, q, 3, 0ms, CancelToken{});
  REQUIRE_FALSE(e);
  REQUIRE(empty.request_count() == 3);
}

TEST_CASE("an answer that is only thinking is not retried: the same request would think again") {
  Rig r;
  r.fake.script(FakeReply{{}, err(Error::Code::OnlyThinking, "the model only thought")}, "reply");
  r.fake.say("Astarion: Hello.");
  auto s = r.start(2);
  r.run();
  REQUIRE(r.outcome);
  REQUIRE(r.outcome->kind == ReplyStream::Outcome::Kind::Failed);
  REQUIRE(r.outcome->error.code == Error::Code::OnlyThinking);
  REQUIRE(r.fake.request_count("reply") == 1);
}

TEST_CASE("an empty answer is not retried by the stream: the conversation retries it with its reminder") {
  Rig r;
  r.fake.script(FakeReply{{}, err(Error::Code::Empty, "empty answer")}, "reply");
  auto s = r.start(2);
  r.run();
  REQUIRE(r.outcome);
  REQUIRE(r.outcome->error.code == Error::Code::Empty);
  REQUIRE(r.fake.request_count("reply") == 1);
}
