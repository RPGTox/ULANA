// List requests: add and remove several characters in one request, as one step: in order, the one-name rule
// inside the list, one reaction, one result each.
#include <catch2/catch_test_macros.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
CharacterFacts npc(std::string name, std::string id = "") {
  auto f = test::ConversationRig::npc(std::move(name));
  f.unique_id = std::move(id);
  return f;
}
int replies(test::ConversationRig& r) {
  int n = 0;
  for (const auto& q : r.llm.requests()) n += q.tag == "reply" ? 1 : 0;  // summaries of the leavers are not reactions
  return n;
}
int game_count(test::ConversationRig& r, const std::string& type) {
  int n = 0;
  for (const auto& c : r.game.commands) n += c.type == type ? 1 : 0;
  return n;
}
}  // namespace

TEST_CASE("a list add starts one conversation; a duplicate in the list is refused; one result each", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.post(AddCharacter{std::vector<CharacterFacts>{npc("Lydia", "1"), npc("Farengar Secret-Fire", "2"), npc("lydia", "3")}, "They meet."},
         "a");
  const Ack& a = r.acks.back();
  REQUIRE(a.done);
  REQUIRE(a.code == codes::kDone);
  REQUIRE(a.items.size() == 3);
  REQUIRE(a.items[0].code == std::string(codes::kDone));
  REQUIRE(a.items[1].code == std::string(codes::kDone));
  REQUIRE(a.items[2].code == std::string(codes::kNamePresent));
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia", "Farengar Secret-Fire"});
  REQUIRE(game_count(r, "conversation_started") == 1);
  REQUIRE(game_count(r, "character_added") == 2);
  REQUIRE(r.llm.request_count() == 0);  // a group never greets: no model call per newcomer
}

TEST_CASE("a list add to a running conversation: in order, one reaction at the next message", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();  // Lydia
  r.post(AddCharacter{std::vector<CharacterFacts>{npc("Farengar Secret-Fire"), npc("Balgruuf")}, "They come in."}, "a");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia", "Farengar Secret-Fire", "Balgruuf"});
  REQUIRE(r.llm.request_count() == 0);  // the joins wait for the next message: one model call, not one per character
  r.llm.say("Balgruuf: Welcome.");
  r.say("Hello all.");
  REQUIRE(r.llm.request_count() == 1);
  const std::string last = r.last_prompt().back().content;
  REQUIRE(last.find("Farengar Secret-Fire joins") != std::string::npos);
  REQUIRE(last.find("Balgruuf joins") != std::string::npos);
}

TEST_CASE("a list where everyone is refused changes nothing and starts nothing", "[protocol]") {
  test::ConversationRig r;
  r.post(AddCharacter{std::vector<CharacterFacts>{npc("Guard|2"), npc("")}, ""}, "a");
  const Ack& a = r.acks.back();
  REQUIRE_FALSE(a.done);
  REQUIRE(a.items.size() == 2);
  REQUIRE(a.items[0].code == std::string(codes::kInvalidName));
  REQUIRE(a.items[1].code == std::string(codes::kInvalid));
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(game_count(r, "conversation_started") == 0);
}

TEST_CASE("a list remove: both leave together, the one who stays reacts once", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({npc("Lydia"), npc("Farengar Secret-Fire"), npc("Balgruuf")});
  r.llm.say("Balgruuf: Safe travels to them.");  // the one reaction (an empty answer would be retried)
  r.post(RemoveCharacter{std::vector<std::string>{"Lydia", "Farengar Secret-Fire", "Nobody"}, "They left for Whiterun.", false}, "rm");
  const Ack& a = r.acks.back();
  REQUIRE(a.done);
  REQUIRE(a.items.size() == 3);
  REQUIRE(a.items[2].code == std::string(codes::kNotIn));
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Balgruuf"});
  REQUIRE(game_count(r, "character_removed") == 2);
  REQUIRE(replies(r) == 1);  // one reaction for the whole change, both departures in it
  const std::string react = r.llm.requests().back().messages.back().content;
  REQUIRE(react.find("Lydia has left") != std::string::npos);
  REQUIRE(react.find("Farengar Secret-Fire has left") != std::string::npos);
}

TEST_CASE("a list remove that leaves no NPC ends the conversation once, with the reason", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({npc("Lydia"), npc("Farengar Secret-Fire")});
  r.post(RemoveCharacter{std::vector<std::string>{"Lydia", "Farengar Secret-Fire"}, "They left.", false}, "rm");
  REQUIRE(r.acks.back().done);
  REQUIRE(game_count(r, "character_removed") == 2);
  REQUIRE(game_count(r, "conversation_ended") == 1);
  REQUIRE(r.phase() == Phase::Idle);
}

TEST_CASE("no conversation: a list remove is ignored no_conversation for each", "[protocol]") {
  test::ConversationRig r;
  r.post(RemoveCharacter{std::vector<std::string>{"Lydia", "Gale"}, "", false}, "rm");
  const Ack& a = r.acks.back();
  REQUIRE_FALSE(a.done);
  REQUIRE(a.code == codes::kNoConversation);
  REQUIRE(a.items.size() == 2);
}

TEST_CASE("adding to a running conversation never starts a turn: no greeting, no reply", "[protocol]") {
  test::ConversationRig r;  // default settings: the NPC greets when a one-on-one starts
  r.voice.autoplay = false;  // the greeting is still being spoken when the first add comes
  r.llm.say("Lydia: Greetings, my Thane.");
  r.start();
  const int after_greeting = replies(r);
  REQUIRE(after_greeting == 1);
  // Added while Lydia's greeting is still being spoken, then while it is the player's turn.
  r.post(AddCharacter{npc("Farengar Secret-Fire", "2"), "He walks up."}, "a");
  r.voice.play_all();
  r.voice.autoplay = true;
  r.post(AddCharacter{npc("Balgruuf", "3"), "The Jarl arrives."}, "b");
  REQUIRE(r.acks.back().done);
  REQUIRE(replies(r) == after_greeting);  // nobody greets or reacts on their own
  REQUIRE(r.phase() == Phase::PlayerTurn);
  // The joins go with the player's next message, in one model call.
  r.llm.say("Balgruuf: Welcome.");
  r.say("Hello, all of you.");
  REQUIRE(replies(r) == after_greeting + 1);
  const std::string last = r.last_prompt().back().content;
  REQUIRE(last.find("Farengar Secret-Fire joins") != std::string::npos);
  REQUIRE(last.find("Balgruuf joins") != std::string::npos);
}

TEST_CASE("an add while the last conversation is being saved waits for the save, then starts", "[protocol]") {
  // Seen in a live run: a mod connected, the manual conversation ended, and the mod's add_character 16 ms later
  // was refused "The last conversation is being saved". It must wait and start the game's conversation.
  test::ConversationRig r;
  r.hold_jobs = true;  // the summary of the ended conversation is still running
  r.llm.say("Lydia: Greetings, my Thane.");
  r.start();
  r.end("game mod connected");
  REQUIRE(r.engine.snapshot()->summarizing);
  r.post(AddCharacter{npc("Farengar Secret-Fire", "2"), "He walks up."}, "a");
  REQUIRE((r.acks.empty() || r.acks.back().id != "a"));  // waiting, not refused
  REQUIRE(r.phase() == Phase::Idle);
  r.llm.say("Farengar Secret-Fire: Yes?");
  r.run_jobs();  // the save ends
  REQUIRE(r.acks.back().id == "a");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Farengar Secret-Fire"});
}
