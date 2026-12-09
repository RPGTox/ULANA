// A game mod may send each NPC's trust towards the player character (character fact
// "trust"). It replaces ULANA's own (counted from past conversations) while the player character it is about plays.
#include <catch2/catch_test_macros.hpp>

#include "core/protocol/codec.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using namespace std::chrono_literals;

namespace {
bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
CharacterFacts with_trust(CharacterFacts f, std::string trust) {
  f.trust = std::move(trust);
  return f;
}
std::string system_prompt(test::ConversationRig& r) { return r.last_prompt()[0].content; }
}  // namespace

TEST_CASE("trust is read from the character facts of a game message", "[protocol]") {
  const auto body = protocol::to_request(
      "characters_update",
      nlohmann::json::parse(R"({"characters": [{"name": "Tav", "gender": "female", "is_player": true},
                                              {"name": "Gale", "gender": "male", "trust": "Close_Friend"}]})"),
      nullptr);
  REQUIRE(body);
  const auto& u = std::get<CharactersUpdate>(*body);
  REQUIRE(u.characters[1].trust == "close_friend");
  REQUIRE(u.characters[0].trust.empty());
}

TEST_CASE("the game's trust replaces ULANA's own in the prompt; without it, ULANA's own", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({with_trust(test::ConversationRig::npc("Lydia"), "lover")});
  r.llm.say("My Thane.");
  r.say("Hello.");
  REQUIRE(has(system_prompt(r), "a lover to Lydia"));
  REQUIRE_FALSE(has(system_prompt(r), "a stranger to Lydia"));

  // A later update changes it.
  CharactersUpdate u;
  u.characters = {with_trust(test::ConversationRig::npc("Dragonborn", "Nord", "male"), ""),
                  with_trust(test::ConversationRig::npc("Lydia"), "enemy")};
  u.characters[0].is_player = true;
  r.post(u);
  r.llm.say("Hm.");
  r.say("Still there?");
  REQUIRE(has(system_prompt(r), "an enemy to Lydia"));
}

TEST_CASE("a trust added with a character is about the current player", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia")});
  AddCharacter a;
  a.characters = {with_trust(test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male"), "friend")};
  r.post(a);
  r.post(RemoveCharacter{"Lydia", "", false});  // one-on-one again (only that prompt names the trust)
  r.llm.say("Greetings.");
  r.say("Hello, Farengar.");
  REQUIRE(has(system_prompt(r), "a friend to Farengar Secret-Fire"));
}

TEST_CASE("after a switch the old player's trust no longer applies; one sent with the new player does", "[protocol]") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({with_trust(test::ConversationRig::npc("Lydia"), "close_friend")});
  r.llm.say("My Thane.");
  r.say("Hello.");
  REQUIRE(has(system_prompt(r), "a close friend to Lydia"));

  // Lydia becomes the player; Dragonborn is the NPC, with ULANA's own trust.
  const auto settle = [&] {
    r.clock.advance(1100ms);
    r.engine.run_until_idle();
  };
  PlayerChanged p;
  p.new_player = test::ConversationRig::npc("Lydia");
  r.post(p);
  settle();
  REQUIRE(r.conv->player_name() == "Lydia");
  r.llm.say("Yes?");
  r.say("It is me now.");
  REQUIRE(has(system_prompt(r), "a stranger to Dragonborn"));

  // The game sends Dragonborn's trust towards Lydia, with Lydia as the player of that update.
  CharactersUpdate u;
  u.characters = {test::ConversationRig::npc("Lydia"), with_trust(test::ConversationRig::npc("Dragonborn", "Nord", "male"), "enemy")};
  u.characters[0].is_player = true;
  r.post(u);
  r.llm.say("Go away.");
  r.say("Dragonborn?");
  REQUIRE(has(system_prompt(r), "an enemy to Dragonborn"));

  // Back to Dragonborn: Lydia's trust was about Dragonborn, so it applies again.
  p.new_player = test::ConversationRig::npc("Dragonborn", "Nord", "male");
  r.post(p);
  settle();
  r.llm.say("Welcome back.");
  r.say("Lydia.");
  REQUIRE(has(system_prompt(r), "a close friend to Lydia"));
}
