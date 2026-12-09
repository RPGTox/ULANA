// Several player characters: an NPC remembers the conversations with every player
// character, player characters remember the ones they had with each other, memory folders are named
// after the character only, and trust counts the part each player character led.
//
// Participants are matched by exact name: 'Whiterun Guard 1' counts 2, 'Whiterun Guard' 0.
#include <catch2/catch_test_macros.hpp>

#include "core/memory/trust.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using namespace std::chrono_literals;

namespace {
memory::ConversationRecord rec(std::vector<memory::Participant> who, std::vector<memory::RecordLine> lines) {
  memory::ConversationRecord r;
  r.participants = std::move(who);
  r.lines = std::move(lines);
  return r;
}
void talk(test::ConversationRig& r, int exchanges) {
  for (int i = 0; i < exchanges; ++i) {
    r.llm.say("Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
}
}  // namespace

TEST_CASE("trust counts only the part each player character led (exact names)") {
  const std::vector<memory::ConversationRecord> records = {
      rec({{"Aela", "", true}, {"Lydia", "", false}}, {{"Aela", true, "Hello", "speech", ""}, {"Lydia", false, "Hi", "speech", ""}}),
      rec({{"Aela", "", true}, {"Whiterun Guard 1", "", true}, {"Lydia", "", false}},
          {{"Aela", true, "Hello", "speech", ""},
           {"Lydia", false, "Hi", "speech", ""},
           {"Whiterun Guard 1", true, "Hey", "speech", ""},
           {"Lydia", false, "Yo", "speech", ""}}),
      rec({{"Lydia", "", false}}, {{"Lydia", false, "Alone.", "speech", ""}}),
  };
  REQUIRE(memory::messages_led_by(records, "Aela") == 4);
  REQUIRE(memory::messages_led_by(records, "Whiterun Guard 1") == 2);
  REQUIRE(memory::messages_led_by(records, "Whiterun Guard") == 0);
  REQUIRE(memory::messages_led_by(records, "Serana") == 0);
  REQUIRE(memory::trust_from_messages(0) == prompts::Trust::Stranger);
  REQUIRE(memory::trust_from_messages(4) == prompts::Trust::Acquaintance);
  REQUIRE(memory::trust_from_messages(10) == prompts::Trust::Friend);
  REQUIRE(memory::trust_from_messages(50) == prompts::Trust::CloseFriend);
}

TEST_CASE("an NPC remembers the conversations with every player character; folders by name only") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.post(PlayerChanged{test::ConversationRig::npc("Aela"), "", std::nullopt});
  r.start();
  talk(r, 3);
  r.llm.say("Aela talked with Lydia.", "summary");
  r.end();
  r.post(PlayerChanged{test::ConversationRig::npc("Serana"), "", std::nullopt});
  r.start();
  talk(r, 3);
  r.llm.say("Serana met Lydia.", "summary");
  r.end();
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"Aela talked with Lydia.", "Serana met Lydia."});
  REQUIRE(r.memory.entries("Aela") == std::vector<std::string>{"Aela talked with Lydia."});
  REQUIRE(r.memory.entries("Serana") == std::vector<std::string>{"Serana met Lydia."});
  REQUIRE(r.sp.fs.exists(P("D:/r/user/games/skyrim_se/worlds/default/characters/Aela/memory.txt")));
  // Trust per player character: each one's own conversation.
  REQUIRE(r.memory.messages_with("Lydia", "Aela") == 6);
  REQUIRE(r.memory.messages_with("Lydia", "Serana") == 6);
}

TEST_CASE("player characters remember the conversations they had with each other; trust after a switch") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.post(PlayerChanged{test::ConversationRig::npc("Aela"), "", std::nullopt});
  r.start({test::ConversationRig::npc("Serana", "Nord vampire", "female")});
  talk(r, 2);  // Aela leads: 4 messages
  r.post(PlayerChanged{test::ConversationRig::npc("Serana", "Nord vampire", "female"), "", std::nullopt});
  r.clock.advance(1100ms);
  r.engine.run_until_idle();  // Serana leads now (nobody reacts to the switch)
  talk(r, 1);  // Serana speaks, Aela answers
  r.llm.say("Aela and Serana talked.", "summary");
  r.end();
  REQUIRE(r.memory.entries("Aela") == std::vector<std::string>{"Aela and Serana talked."});
  REQUIRE(r.memory.entries("Serana") == std::vector<std::string>{"Aela and Serana talked."});
  // Serana's record: Aela led the first part (4 messages), Serana the rest.
  REQUIRE(r.memory.messages_with("Serana", "Aela") == 4);
  REQUIRE(r.memory.messages_with("Aela", "Serana") >= 2);
}
