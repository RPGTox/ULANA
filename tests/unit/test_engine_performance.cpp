// Performance: a prompt for a group of 4 with 30 memories is
// built in 20 ms or less; an end request stops speech, listening and generation within 0.3 s.
// Times are the median of repeated runs (wall clock), so one slow run of the machine does not fail
// the test. The engine runs its requests on one thread: what is measured is that thread's work.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include "core/prompts/prompt_builder.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;
using Ms = std::chrono::duration<double, std::milli>;

namespace {
// The targets are for the optimised build users run (NDEBUG). A Debug build (the tests and linux-core
// presets) is several times slower: there a looser bound still catches a real slowdown.
#ifdef NDEBUG
constexpr double kBuildLimitMs = 20.0;
constexpr double kEndLimitMs = 300.0;
#else
constexpr double kBuildLimitMs = 200.0;
constexpr double kEndLimitMs = 300.0;
#endif

template <class F>
double median_ms(int runs, F&& f) {
  std::vector<double> t;
  for (int i = 0; i < runs; ++i) {
    const auto start = std::chrono::steady_clock::now();
    f();
    t.push_back(Ms(std::chrono::steady_clock::now() - start).count());
  }
  std::sort(t.begin(), t.end());
  return t[t.size() / 2];
}
}  // namespace

TEST_CASE("a group prompt with 4 characters and 30 memories each builds in 20 ms or less") {
  test::ConversationRig r;  // shipped Skyrim parts, real memory store
  const std::vector<std::string> npcs = {"Lydia", "Farengar Secret-Fire", "Irileth", "Balgruuf the Greater"};
  for (const auto& n : npcs) {
    std::vector<std::string> entries;
    for (int i = 0; i < 30; ++i)
      entries.push_back(n + " remembers conversation number " + std::to_string(i) +
                        " with the Dragonborn about dragons, the war and the Jarl's court.");
    REQUIRE(r.memory.add_entries({{n, entries}}));
  }
  std::vector<CharacterFacts> who;
  for (const auto& n : npcs) who.push_back(test::ConversationRig::npc(n));
  r.st.player_speaks_first = true;
  r.start(who);
  for (const auto& n : npcs)
    r.post(ContextUpdate{n, {ContextBlock{"health", n + " is unhurt.", 50, ContextBlock::Ttl::Conversation}}});
  for (int i = 0; i < 10; ++i) {
    r.llm.say("Lydia: Answer " + std::to_string(i) + ". Irileth: Agreed.");
    r.say("Question " + std::to_string(i) + "?");
  }
  REQUIRE(r.phase() == Phase::PlayerTurn);

  // The same work as one reply: the prompt input (memories read from the store) and the build.
  const auto st = r.st;
  prompts::PromptInput in;
  const double ms = median_ms(15, [&] {
    in.participants.clear();
    for (const auto& n : npcs) {
      prompts::PromptCharacter pc;
      pc.character.name = pc.character.base_name = n;
      pc.character.key = "name:" + n;
      pc.character.bio = n + " serves the Jarl of Whiterun.";
      pc.blocks = {ContextBlock{"health", n + " is unhurt.", 50, ContextBlock::Ttl::Conversation}};
      in.participants.push_back(pc);
    }
    prompts::PromptCharacter player;
    player.character.name = player.character.base_name = "Dragonborn";
    player.character.key = "name:dragonborn";
    player.is_player = true;
    in.participants.push_back(player);
    in.group = true;
    in.common = st.common;
    in.context_size = 8192;
    in.memory_variants = r.memory.prompt_variants(npcs, *r.sp.parts);
    in.history.clear();
    for (int i = 0; i < 20; ++i) in.history.push_back({{}, {{"name:dragonborn", "Dragonborn", "Line " + std::to_string(i), false, false}}});
    const auto built = prompts::build_prompt(in, *r.sp.parts, r.tokens);
    REQUIRE_FALSE(built.messages.empty());
  });
  INFO("median build: " << ms << " ms");
  CHECK(ms <= kBuildLimitMs);
  REQUIRE(in.memory_variants.size() > 1);  // the memories were really there
}

TEST_CASE("an end request stops speech, listening and generation within 0.3 s") {
  std::vector<double> times;
  for (int run = 0; run < 5; ++run) {
    test::ConversationRig r;
    r.hold_jobs = true;        // the summary runs on a worker in the app: not part of stopping
    r.voice.autoplay = false;  // a line keeps playing
    r.st.player_speaks_first = true;
    r.start();
    llm::FakeReply streaming;
    streaming.chunks = {"I will tell you everything. ", "It started long ago. ", "And then..."};
    streaming.hold = true;
    r.llm.script(streaming, "reply");
    r.say("Tell me a long story.");
    r.llm.release(1);  // the first sentence plays, the rest is still being generated
    r.engine.run_until_idle();
    REQUIRE(r.phase() == Phase::NpcTurn);
    const std::size_t stops = r.voice.stops.size();

    const auto start = std::chrono::steady_clock::now();
    r.end("");  // posts the request and runs the engine until it is idle
    times.push_back(Ms(std::chrono::steady_clock::now() - start).count());

    REQUIRE(r.phase() == Phase::Idle);
    REQUIRE(r.voice.stops.size() > stops);  // speech stopped
    r.llm.release();                        // generation was cancelled: nothing more is spoken
    r.engine.run_until_idle();
    for (const auto& t : r.voice.texts()) REQUIRE(t.find("It started long ago") == std::string::npos);
  }
  std::sort(times.begin(), times.end());
  INFO("median end: " << times[times.size() / 2] << " ms");
  CHECK(times[times.size() / 2] <= kEndLimitMs);
}
