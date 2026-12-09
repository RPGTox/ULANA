// NPC reactions to events: at once on the player's turn, queued while a reply plays,
// interrupt with audio stop, merged when queued together, joined to a waiting line (queued nudge dropped),
// empty = nudge part.
#include <catch2/catch_test_macros.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
std::vector<std::string> user_messages(const std::vector<llm::Message>& p) {
  std::vector<std::string> out;
  for (const auto& m : p)
    if (m.role == llm::Message::Role::User) out.push_back(m.content);
  return out;
}
const char* kNudge = "(It is up to Lydia to react to what is going on or to say what is on their mind.)";
}  // namespace

TEST_CASE("reaction on the player's turn: at once, the event alone") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Watch out!");
  r.post(NpcReaction{"A bandit hit Dragonborn with an Iron Sword.", false});
  REQUIRE(r.last_prompt().back().content == "(A bandit hit Dragonborn with an Iron Sword.)");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Watch out!"});
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("an empty reaction nudges; earlier game events come first, the nudge last") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Hm.");
  r.post(NpcReaction{"", false});
  REQUIRE(r.last_prompt().back().content == kNudge);
  r.post(GameEvent{"Dragonborn drew an Iron Sword."});
  r.llm.say("Careful with that.");
  r.post(NpcReaction{"", false});
  REQUIRE(r.last_prompt().back().content == std::string("(Dragonborn drew an Iron Sword.) ") + kNudge);
}

TEST_CASE("with an event there is no nudge; game events come before it") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(GameEvent{"Lydia is about to die!"});
  r.llm.say("Ugh.");
  r.post(NpcReaction{"Lydia has died!", false});
  REQUIRE(r.last_prompt().back().content == "(Lydia is about to die!) (Lydia has died!)");
}

TEST_CASE("a reaction during the greeting reply starts once the reply is over; two become one") {
  test::ConversationRig r;
  r.voice.autoplay = false;
  llm::FakeReply greeting;
  greeting.chunks = {"Greetings, my Thane."};
  greeting.hold = true;
  r.llm.script(greeting, "reply");
  r.start();
  r.post(NpcReaction{"Dragonborn tripped.", false});
  r.post(NpcReaction{"Dragonborn fell.", false});
  REQUIRE(r.llm.request_count("reply") == 1);
  r.llm.say("Are you hurt?");
  r.llm.release();
  r.engine.run_until_idle();
  r.voice.autoplay = true;
  r.voice.play_all();
  r.engine.run_until_idle();
  REQUIRE(r.llm.request_count("reply") == 2);
  REQUIRE(user_messages(r.last_prompt()) ==
          std::vector<std::string>{"Dragonborn: Hello Lydia.", "(Dragonborn tripped.) (Dragonborn fell.)"});
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("a waiting line takes the queued reaction's events; the queued nudge is dropped") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.allow_interruption = false;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Let me see.");
  r.say("Look at this.");
  r.post(NpcReaction{"Dragonborn tripped.", false});
  r.post(NpcReaction{"", false});
  r.say("Oi oi.");
  r.llm.say("Get up.");
  r.voice.autoplay = true;
  r.voice.play_all();
  r.engine.run_until_idle();
  REQUIRE(r.last_prompt().back().content == "(Dragonborn tripped.) Dragonborn: Oi oi.");
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("an interrupting reaction cuts the reply and its audio") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Let me tell you about my day.");
  r.say("How was your day?");
  REQUIRE(r.phase() == Phase::NpcTurn);
  r.llm.say("A dragon!");
  r.voice.autoplay = true;
  r.post(NpcReaction{"A dragon lands nearby.", true});
  REQUIRE(r.voice.stops == std::vector<std::string>{"*"});
  REQUIRE(r.last_prompt().back().content == "(A dragon lands nearby.)");
  REQUIRE(r.voice.texts().back() == "A dragon!");
}

TEST_CASE("a reaction stops a mic wait; none without a conversation") {
  test::ConversationRig r;
  r.post(NpcReaction{"Boom.", false}, "x");
  REQUIRE_FALSE(r.acks.back().done);
  r.st.player_speaks_first = true;
  r.start();
  const int before = r.mic.cancels;
  r.llm.say("What was that?");
  r.post(NpcReaction{"Boom.", false});
  REQUIRE(r.mic.cancels == before + 1);
}

TEST_CASE("a reaction counts for the summary and is part of the record") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Hm.");
  r.post(NpcReaction{"A wolf howls.", false});
  r.end();
  const auto recs = r.memory.records("Lydia");
  REQUIRE(recs.size() == 1);
  REQUIRE(recs[0].lines.size() == 2);
  REQUIRE(recs[0].lines[0].kind == "event");
  REQUIRE(recs[0].lines[0].text == "A wolf howls.");
}
