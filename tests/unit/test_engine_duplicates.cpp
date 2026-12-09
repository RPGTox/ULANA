// A conversation never holds two characters with the same name (folded: case and accents), participants and the
// played character alike. This replaces the old numbering of duplicates.
#include <catch2/catch_test_macros.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using test::ConversationRig;

TEST_CASE("start with the same name twice keeps the first and refuses the second") {
  ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({ConversationRig::npc("Goblin", "Goblin", "male"), ConversationRig::npc("goblin", "Goblin", "male")});
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Goblin"});
  REQUIRE(r.overlay.noticed("goblin is already in the conversation"));
  for (const auto& n : r.engine.snapshot()->participants) REQUIRE(n.find("Goblin 2") == std::string::npos);
}

TEST_CASE("adding a name already in the conversation is refused with the reason, nothing is said") {
  ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({ConversationRig::npc("Lydia")});
  const auto spoken = r.voice.spoken.size();
  r.post(AddCharacter{ConversationRig::npc("LYDIA"), ""}, "a1");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.acks.back().why.find("already in the conversation") != std::string::npos);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia"});
  REQUIRE(r.voice.spoken.size() == spoken);
}

TEST_CASE("a participant cannot have the played character's name") {
  ConversationRig r;  // player_name = Dragonborn
  r.st.player_speaks_first = true;
  r.start({ConversationRig::npc("Lydia")});
  r.post(AddCharacter{ConversationRig::npc("Dragonborn"), ""}, "a2");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia"});
  ConversationRig r2;
  r2.start({ConversationRig::npc("Lydia"), ConversationRig::npc("dragonborn")});
  REQUIRE(r2.engine.snapshot()->participants == std::vector<std::string>{"Lydia"});
  REQUIRE(r2.overlay.noticed("already in the conversation"));
}

TEST_CASE("folded names: case makes no difference, accented letters included") {
  ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({ConversationRig::npc("Élodie")});
  r.post(AddCharacter{ConversationRig::npc("éLODIE"), ""}, "a3");
  REQUIRE_FALSE(r.acks.back().done);
}

TEST_CASE("a character can be added again after it left") {
  ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({ConversationRig::npc("Lydia"), ConversationRig::npc("Farengar Secret-Fire", "Nord", "male")});
  r.post(RemoveCharacter{"Lydia", "", false}, "rm");
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Farengar Secret-Fire"});
  r.post(AddCharacter{ConversationRig::npc("Lydia"), ""}, "add");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Farengar Secret-Fire", "Lydia"});
}
