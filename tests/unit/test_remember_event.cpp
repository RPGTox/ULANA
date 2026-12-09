// Remembered events: word for
// word on one line when not in a conversation, after the memories already there, nothing for an
// empty event or no names, capitals when asked, held for a participant until after the summary
// (also when too short to summarise), only the leaving character's held event at its removal.
// Held events survive a crash through held_events.json (the checkpoint part).
#include <catch2/catch_test_macros.hpp>

#include "core/memory/remember_queue.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;

TEST_CASE("remembered word for word on one line, after earlier memories, without a conversation") {
  test::ConversationRig r;
  r.memory.add_entries({{"Lydia", {"An earlier conversation."}}});
  r.post(RememberEvent{{"Lydia", " "}, "Lydia  saw\n a dragon.", false}, "a");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"An earlier conversation.", "Lydia saw a dragon."});
}

TEST_CASE("nothing remembered for an empty event or no names") {
  test::ConversationRig r;
  r.post(RememberEvent{{"Lydia"}, "   ", false}, "a");
  REQUIRE_FALSE(r.acks.back().done);
  r.post(RememberEvent{{}, "Something.", false}, "b");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.memory.entries("Lydia").empty());
}

TEST_CASE("the capitals option") {
  test::ConversationRig r;
  r.post(RememberEvent{{"Lydia"}, "Lydia saw Ulfric die. Ça va, Ærøskøbing.", true});
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"LYDIA SAW ULFRIC DIE. ÇA VA, ÆRØSKØBING."});
  REQUIRE(memory::to_upper_utf8("straße ёж ωμέγα") == "STRAßE ЁЖ ΩΜΈΓΑ");
}

TEST_CASE("a participant holds the event until after the summary") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
  r.post(RememberEvent{{"Lydia"}, "Lydia saw a dragon.", false});
  REQUIRE(r.memory.entries("Lydia").empty());
  REQUIRE(r.memory.held_events("Lydia") == std::vector<std::string>{"Lydia saw a dragon."});
  r.llm.say("They talked.", "summary");
  r.end();
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"They talked.", "Lydia saw a dragon."});
  REQUIRE(r.memory.held_events("Lydia").empty());
}

TEST_CASE("held, then written even when the conversation is too short to summarise") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Hm.");
  r.say("Hello.");
  r.post(RememberEvent{{"Lydia"}, "Lydia saw a dragon.", false});
  REQUIRE(r.memory.entries("Lydia").empty());
  r.end();
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"Lydia saw a dragon."});
}

TEST_CASE("not held for someone outside the conversation, nor before anything was said") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(RememberEvent{{"Lydia", "Farengar"}, "A dragon was seen.", false});
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"A dragon was seen."});  // nothing said yet
  REQUIRE(r.memory.entries("Farengar") == std::vector<std::string>{"A dragon was seen."});
  r.llm.say("Hm.");
  r.say("Hello.");
  r.post(RememberEvent{{"Farengar"}, "Farengar studied.", false});
  REQUIRE(r.memory.entries("Farengar").size() == 2);
}

TEST_CASE("only the leaving character's held event is written when it leaves") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male")});
  r.llm.say("Lydia: Yes.");
  r.say("Hello both.");
  r.post(RememberEvent{{"Lydia", "Farengar Secret-Fire"}, "A dragon was seen.", false});
  r.llm.say("Lydia: He left.");
  r.post(RemoveCharacter{"Farengar Secret-Fire", "He went to his study.", false});
  REQUIRE(r.memory.entries("Farengar Secret-Fire") ==
          std::vector<std::string>{"A dragon was seen.", "He went to his study."});
  REQUIRE(r.memory.entries("Lydia").empty());
  REQUIRE(r.memory.held_events("Lydia") == std::vector<std::string>{"A dragon was seen."});
}
