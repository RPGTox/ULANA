// Request handling with the real conversation logic (ordered and immediate lanes): ordered
// requests keep their order behind a waiting start, immediate ones are handled at once while the
// engine waits for the model, the voices or a summary.
#include <catch2/catch_test_macros.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

TEST_CASE("a player line posted behind a waiting start goes to the new conversation, in order") {
  test::ConversationRig r;
  std::vector<std::function<void()>> jobs;
  ConversationDeps d{r.engine, r.llm, *r.sp.parts, r.tokens, r.profile, r.memory, r.summarizer, r.voice, r.overlay};
  d.settings = [&r] { return r.st; };
  d.background = [&jobs](std::function<void()> j) { jobs.push_back(std::move(j)); };
  Conversation conv(std::move(d));
  r.engine.set_logic(&conv);
  r.st.player_speaks_first = true;
  r.start();
  r.end();  // the summary job waits
  r.engine.post({"s", StartConversation{{test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male")}, ""}});
  r.engine.post({"p", PlayerLine{"Hello, wizard.", false}});
  // Immediate requests are answered while the start waits.
  r.engine.post({"e", GameEvent{"Nothing runs."}});
  r.engine.run_until_idle();
  REQUIRE(r.engine.deferred_count() == 2);
  REQUIRE(r.acks.size() == 1);
  REQUIRE(r.acks[0].id == "e");
  REQUIRE_FALSE(r.acks[0].done);
  r.llm.say("Yes?");
  for (std::size_t i = 0; i < jobs.size(); ++i) jobs[i]();
  r.engine.run_until_idle();
  REQUIRE(r.acks.size() == 3);
  REQUIRE(r.acks[1].id == "s");
  REQUIRE(r.acks[2].id == "p");
  REQUIRE(r.acks[2].done);
  REQUIRE(r.last_prompt().back().content == "Dragonborn: Hello, wizard.");
  REQUIRE(conv.participant_names() == std::vector<std::string>{"Farengar Secret-Fire"});
  r.engine.set_logic(r.conv.get());
}

TEST_CASE("immediate requests are handled while a reply streams") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  llm::FakeReply held;
  held.chunks = {"Let me think. ", "Yes."};
  held.hold = true;
  r.llm.script(held, "reply");
  r.say("Will you come?");
  REQUIRE(r.phase() == Phase::NpcTurn);
  r.post(GameEvent{"It starts to rain."}, "e");
  r.post(AddCharacter{test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male"), ""}, "a");
  r.post(RememberEvent{{"Lydia"}, "Lydia got wet.", false}, "m");
  REQUIRE(r.acks.size() == 3);
  for (const auto& a : r.acks) REQUIRE(a.done);
  REQUIRE(r.llm.held() == 1);  // the stream is still waiting
  r.llm.release();
  r.engine.run_until_idle();
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.memory.held_events("Lydia") == std::vector<std::string>{"Lydia got wet."});
}

TEST_CASE("one-on-one messages name the speaker") {
  test::ConversationRig r;
  r.llm.say("Who goes there?");
  r.start();
  r.llm.say("Hm.");
  r.say("Oi oi.");
  const auto p = r.last_prompt();
  REQUIRE(p[1].content == "Dragonborn: Hello Lydia.");
  REQUIRE(p[2].content == "Lydia: Who goes there?");
  REQUIRE(p.back().content == "Dragonborn: Oi oi.");
}
