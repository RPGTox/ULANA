// Engine skeleton: ordered lane in order,
// immediate lane during waits, acks, snapshot, timers, worker tasks; FakeLlm basics.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/clock.hpp"
#include "core/engine/engine.hpp"
#include "core/llm/fake_llm.hpp"

using namespace ulana;
using namespace ulana::engine;

namespace {
// A logic that records what it handled and refuses player lines while `busy`.
struct Logic final : IEngineLogic {
  Engine* engine = nullptr;
  bool busy = false;
  std::vector<std::string> handled;
  Result handle(const Request& r) override {
    if (const auto* p = std::get_if<PlayerLine>(&r.body)) {
      if (busy) return Result::defer();
      handled.push_back("line:" + p->text);
      return Result::done();
    }
    if (std::holds_alternative<StartConversation>(r.body)) {
      handled.push_back("start");
      return Result::done();
    }
    if (const auto* e = std::get_if<GameEvent>(&r.body)) {
      handled.push_back("event:" + e->text);
      return Result::done();
    }
    if (std::holds_alternative<RemoveCharacter>(r.body)) return Result::ignored("not a participant");
    return Result::done();
  }
};

struct Rig {
  FakeClock clock;
  Engine engine{clock, Engine::Threading::Manual};
  Logic logic;
  std::vector<Ack> acks;
  Rig() {
    logic.engine = &engine;
    engine.set_logic(&logic);
    engine.set_ack_handler([this](const Ack& a) { acks.push_back(a); });
  }
};
}  // namespace

TEST_CASE("ordered requests run in arrival order; a deferred one keeps its place") {
  Rig r;
  r.logic.busy = true;
  r.engine.post({"", PlayerLine{"one"}});
  r.engine.post({"", PlayerLine{"two"}});
  r.engine.run_until_idle();
  REQUIRE(r.logic.handled.empty());
  REQUIRE(r.engine.deferred_count() == 2);
  // Immediate requests are handled while the ordered ones wait.
  r.engine.post({"", GameEvent{"a wolf howls"}});
  r.engine.run_until_idle();
  REQUIRE(r.logic.handled == std::vector<std::string>{"event:a wolf howls"});
  // An ordered request arriving now waits behind the deferred ones.
  r.engine.post({"", StartConversation{}});
  r.engine.run_until_idle();
  REQUIRE(r.logic.handled.size() == 1);
  r.logic.busy = false;
  r.engine.state_changed();
  REQUIRE(r.logic.handled == std::vector<std::string>{"event:a wolf howls", "line:one", "line:two", "start"});
  REQUIRE(r.engine.deferred_count() == 0);
}

TEST_CASE("requests with an id are acknowledged: done, or ignored with the reason") {
  Rig r;
  r.engine.post({"req_1", GameEvent{"x"}});
  r.engine.post({"req_2", RemoveCharacter{"Nobody", "", false}});
  r.engine.post({"", GameEvent{"no id, no ack"}});
  r.engine.run_until_idle();
  REQUIRE(r.acks.size() == 2);
  REQUIRE(r.acks[0].id == "req_1");
  REQUIRE(r.acks[0].done);
  REQUIRE(r.acks[1].id == "req_2");
  REQUIRE_FALSE(r.acks[1].done);
  REQUIRE(r.acks[1].why == "not a participant");
}

TEST_CASE("immediate lane: only start and player lines are ordered") {
  REQUIRE_FALSE(is_immediate(PlayerLine{}));
  REQUIRE_FALSE(is_immediate(StartConversation{}));
  REQUIRE(is_immediate(EndConversation{}));
  REQUIRE(is_immediate(NpcReaction{}));
  REQUIRE(is_immediate(RemoveCharacter{}));
  REQUIRE(is_immediate(RememberEvent{}));
  REQUIRE(std::string(request_name(VanillaLine{})) == "vanilla_line");
}

TEST_CASE("timers fire on the engine clock, in time order, and can be cancelled") {
  Rig r;
  std::vector<int> fired;
  r.engine.schedule_in(std::chrono::milliseconds(500), [&] { fired.push_back(2); });
  r.engine.schedule_in(std::chrono::milliseconds(100), [&] { fired.push_back(1); });
  const auto id = r.engine.schedule_in(std::chrono::milliseconds(300), [&] { fired.push_back(99); });
  r.engine.cancel_timer(id);
  r.engine.run_until_idle();
  REQUIRE(fired.empty());
  r.clock.advance(std::chrono::milliseconds(1000));
  r.engine.run_until_idle();
  REQUIRE(fired == std::vector<int>{1, 2});
}

TEST_CASE("worker tasks run on the engine thread; the snapshot is published with a new version") {
  Rig r;
  bool ran = false;
  r.engine.post_task([&] {
    ran = true;
    EngineSnapshot s;
    s.running = true;
    s.participants = {"Astarion"};
    r.engine.publish(s);
  });
  REQUIRE(r.engine.snapshot()->version == 0);
  r.engine.run_until_idle();
  REQUIRE(ran);
  REQUIRE(r.engine.snapshot()->running);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Astarion"});
  REQUIRE(r.engine.snapshot()->version == 1);
}

TEST_CASE("own thread: posted requests are handled without run_until_idle") {
  SystemClock clock;
  Engine engine(clock, Engine::Threading::OwnThread);
  Logic logic;
  engine.set_logic(&logic);
  std::mutex mu;
  std::condition_variable cv;
  bool acked = false;
  engine.set_ack_handler([&](const Ack&) {
    std::lock_guard lock(mu);
    acked = true;
    cv.notify_all();
  });
  engine.start();
  engine.post({"x", GameEvent{"e"}});
  std::unique_lock lock(mu);
  REQUIRE(cv.wait_for(lock, std::chrono::seconds(5), [&] { return acked; }));
  lock.unlock();
  engine.stop();
}

TEST_CASE("FakeLlm streams scripted chunks, holds them on request, records requests") {
  llm::FakeLlm fake;
  fake.say("Hello there.");
  fake.script(llm::FakeReply{{"One. ", "Two."}, std::nullopt, 0, true});
  std::vector<std::string> got;
  bool done = false;
  auto on = [&](const llm::Event& e) {
    if (e.kind == llm::Event::Kind::Token) got.push_back(e.text);
    if (e.kind == llm::Event::Kind::Done) done = true;
  };
  fake.stream(llm::Request{{}, {}, {}, std::nullopt, "reply"}, on, CancelToken{});
  REQUIRE(got == std::vector<std::string>{"Hello there."});
  REQUIRE(done);
  got.clear();
  done = false;
  fake.stream(llm::Request{{}, {}, {}, std::nullopt, "reply"}, on, CancelToken{});
  REQUIRE(got.empty());
  REQUIRE(fake.held() == 1);
  fake.release(1);
  REQUIRE(got == std::vector<std::string>{"One. "});
  REQUIRE_FALSE(done);
  fake.release();
  REQUIRE(got == std::vector<std::string>{"One. ", "Two."});
  REQUIRE(done);
  REQUIRE(fake.request_count("reply") == 2);
  // No script left: an empty-answer error, never a hang.
  bool error = false;
  fake.stream(llm::Request{}, [&](const llm::Event& e) { error = error || e.kind == llm::Event::Kind::Error; }, CancelToken{});
  REQUIRE(error);
}
