// A switch to a character who is not in the conversation (Character.distance_m): near -> steps in as the player
// (the old player stays), far -> the conversation ends with no reason; positions, then the game's hint, then the
// per-game default; a character who left comes back as the player.
#include <catch2/catch_test_macros.hpp>

#include "core/engine/switch_policy.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using namespace std::chrono_literals;
using Phase = Conversation::Phase;

namespace {
bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
CharacterFacts farengar() { return test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male"); }
PlayerChanged to(CharacterFacts f, std::optional<bool> near = std::nullopt) {
  PlayerChanged p;
  p.new_player = std::move(f);
  p.is_near = near;
  return p;
}
void settle(test::ConversationRig& r) {
  r.clock.advance(1100ms);
  r.engine.run_until_idle();
}
}  // namespace

TEST_CASE("near outsider steps in as the player; the old player stays; replies address it") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Yes, my Thane.");
  r.say("Lydia, wait here.");
  r.post(to(farengar(), true));
  settle(r);
  REQUIRE(r.conv->player_name() == "Farengar Secret-Fire");
  REQUIRE(r.conv->participant_names() == std::vector<std::string>{"Lydia", "Dragonborn"});
  REQUIRE(r.llm.request_count("reply") == 1);  // nobody reacts to a switch
  REQUIRE(r.phase() == Phase::PlayerTurn);
  r.llm.say("Farengar, welcome.");
  r.say("Greetings.");
  const auto p = r.last_prompt();
  // Stepping in is an event of the new player's first message.
  REQUIRE(contains(p.back().content, "(Farengar Secret-Fire steps in and now speaks with Lydia and Dragonborn.)"));
  REQUIRE(contains(p.back().content, "Farengar Secret-Fire: Greetings."));
  REQUIRE(contains(p.back().content, "(Farengar Secret-Fire is now the one talking to you."));
  REQUIRE(contains(p[0].content, "Farengar Secret-Fire is someone else"));
  REQUIRE(r.voice.texts().back() == "Farengar, welcome.");
  // The newcomer gets this conversation in its memory like any participant.
  for (int i = 0; i < 2; ++i) {
    r.llm.say("Lydia: Hm " + std::to_string(i) + ".");
    r.say("Line " + std::to_string(i) + ".");
  }
  r.llm.say("They talked.", "summary");
  r.end();
  REQUIRE(r.memory.entries("Farengar Secret-Fire") == std::vector<std::string>{"They talked."});
  REQUIRE(r.memory.entries("Dragonborn") == std::vector<std::string>{"They talked."});
  const auto rec = r.memory.records("Lydia")[0];
  for (const auto& part : rec.participants)
    if (part.name != "Lydia") REQUIRE(part.was_player);  // both led a part
}

TEST_CASE("far: the conversation ends at once, without a reason, saved; nothing spoken after") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Let me think about it.");
  r.say("Lydia?");
  const std::size_t spoken = r.voice.spoken.size();
  r.post(to(farengar(), false));
  settle(r);
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(r.voice.stops == std::vector<std::string>{"*"});
  REQUIRE(r.voice.spoken.size() == spoken);
  const auto recs = r.memory.records("Lydia");
  REQUIRE(recs.size() == 1);
  REQUIRE(recs[0].end_reason.empty());
  REQUIRE_FALSE(r.overlay.noticed("ended:"));
}

TEST_CASE("unknown distance: the per-game default (near unless changed)") {
  {
    test::ConversationRig r;
    r.st.player_speaks_first = true;
    r.start();
    r.llm.say("Who is there?");
    r.post(to(farengar()));
    settle(r);
    REQUIRE(r.conv->player_name() == "Farengar Secret-Fire");
  }
  {
    test::ConversationRig r;
    r.st.player_speaks_first = true;
    r.st.switch_default_near = false;
    r.start();
    r.post(to(farengar()));
    settle(r);
    REQUIRE(r.phase() == Phase::Idle);
  }
}

TEST_CASE("near / far: positions, then the hint, then the default") {
  CharacterFacts f = farengar();
  REQUIRE(switch_is_near(f, std::nullopt, 20, true));
  REQUIRE_FALSE(switch_is_near(f, std::nullopt, 20, false));
  REQUIRE_FALSE(switch_is_near(f, false, 20, true));  // the hint beats the default
  f.distance_m = 5;
  REQUIRE(switch_is_near(f, false, 20, false));  // positions beat both
  f.distance_m = 50;
  REQUIRE_FALSE(switch_is_near(f, true, 20, true));
  REQUIRE(decide_switch(true, true, false) == SwitchKind::None);
  REQUIRE(decide_switch(false, true, false) == SwitchKind::Swap);  // a participant is always a swap
  REQUIRE(decide_switch(false, false, true) == SwitchKind::StepIn);
  REQUIRE(decide_switch(false, false, false) == SwitchKind::Far);
}

TEST_CASE("a character who left comes back as the player with the history continuous") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  r.llm.say("Farengar Secret-Fire: I study dragons.");
  r.say("What do you do, Farengar?");
  r.llm.say("Lydia: He is gone.");
  r.post(RemoveCharacter{"Farengar Secret-Fire", "He went to his study.", false});
  r.post(to(farengar(), true));
  settle(r);
  REQUIRE(r.conv->player_name() == "Farengar Secret-Fire");
  r.llm.say("Farengar, you are back.");
  r.say("I am back.");
  const auto p = r.last_prompt();
  // His earlier line is now one of the player's lines (a user message), not narration of someone who left.
  bool found = false;
  for (const auto& m : p)
    if (m.role == llm::Message::Role::User && contains(m.content, "Farengar Secret-Fire: I study dragons.")) found = true;
  REQUIRE(found);
}

TEST_CASE("a player change with no conversation sets the player of the next one") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.post(to(test::ConversationRig::npc("Serana", "Nord vampire", "female")), "p");
  REQUIRE(r.acks.back().done);
  r.start();
  REQUIRE(r.conv->player_name() == "Serana");
}
