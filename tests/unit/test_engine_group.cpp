// Group conversations.
#include <catch2/catch_test_macros.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
CharacterFacts farengar() { return test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male"); }
}  // namespace

TEST_CASE("group: no greeting, the group prompt, everyone's name, multi limits") {
  test::ConversationRig r;
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  REQUIRE(r.phase() == Phase::PlayerTurn);  // a group never greets
  REQUIRE(r.llm.request_count() == 0);
  r.llm.say("Lydia: Welcome back. Farengar Secret-Fire: Indeed, welcome.");
  r.say("Hello, both of you.");
  const auto req = r.llm.requests().back();
  REQUIRE(req.min_max_tokens == std::optional<int>(250));
  REQUIRE(contains(req.messages[0].content, "Lydia and Farengar Secret-Fire"));
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Welcome back.", "Indeed, welcome."});
  REQUIRE(r.voice.spoken[1].speaker.name == "Farengar Secret-Fire");
  REQUIRE(r.last_prompt().back().content == "Dragonborn: Hello, both of you.");
}

TEST_CASE("add with a reason: one-on-one becomes a group; the reason goes to everyone as an event") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(AddCharacter{farengar(), "He walks up."}, "a");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia", "Farengar Secret-Fire"});
  r.llm.say("Farengar Secret-Fire: Greetings.");
  r.say("Who is this?");
  REQUIRE(r.last_prompt().back().content ==
          "(Farengar Secret-Fire joins the conversation. He walks up.) Dragonborn: Who is this?");
  REQUIRE(r.llm.requests().back().min_max_tokens == std::optional<int>(250));
  // The newest NPC speaks first.
  REQUIRE(r.voice.spoken.back().speaker.name == "Farengar Secret-Fire");
  // Adding the same character (same id) twice is ignored.
  auto again = farengar();
  again.unique_id = "f1";
  r.post(AddCharacter{again, ""});
  r.post(AddCharacter{again, ""}, "b");
  REQUIRE_FALSE(r.acks.back().done);
}

TEST_CASE("add with no conversation running starts one") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.post(AddCharacter{test::ConversationRig::npc("Lydia"), "She comes over."}, "a");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("remove with a reason: the others react at once; the leaver remembers; the last one ends") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Lydia: Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
  r.llm.say("Dragonborn and the others talked.", "summary");
  r.llm.say("Lydia: No! Farengar!");
  r.post(RemoveCharacter{"Farengar Secret-Fire", "Farengar died.", true});
  // The others react to it at once.
  REQUIRE(r.last_prompt().back().content == "(Farengar Secret-Fire has left the conversation. Farengar died.)");
  REQUIRE(r.voice.texts().back() == "No! Farengar!");
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia"});
  // The leaver's memory: the conversation so far, then the reason (capitals) as its closing event.
  REQUIRE(r.memory.entries("Farengar Secret-Fire") ==
          std::vector<std::string>{"Dragonborn and the others talked.", "FARENGAR DIED."});
  REQUIRE(r.memory.records("Farengar Secret-Fire").size() == 1);
  REQUIRE(r.memory.records("Lydia").empty());  // Lydia's comes at the end
  REQUIRE(r.memory.entries("Dragonborn").empty());
  // The last other character leaves: the end, with that reason.
  r.llm.say("Lydia had a sad day.", "summary");
  r.post(RemoveCharacter{"Lydia", "Lydia left to bury him.", false});
  REQUIRE(r.phase() == Phase::Idle);
  const auto recs = r.memory.records("Lydia");
  REQUIRE(recs.size() == 1);
  REQUIRE(recs[0].end_reason == "Lydia left to bury him.");
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"Lydia had a sad day.", "Lydia left to bury him."});
  REQUIRE(r.overlay.noticed("Lydia left to bury him."));
}

TEST_CASE("remove: unknown names and the player are ignored") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(RemoveCharacter{"Nobody", "", false}, "a");
  REQUIRE_FALSE(r.acks.back().done);
  r.post(RemoveCharacter{"Dragonborn", "", false}, "b");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("end with a reason: stops at once; the reason is in the record and given to the summary") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Lydia: Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
  r.voice.autoplay = false;
  r.llm.say("Lydia: Let me think.");
  r.say("Well?");
  r.llm.say("They were interrupted by a dragon.", "summary");
  r.end("A dragon attacked.");
  REQUIRE(r.voice.stops == std::vector<std::string>{"*"});
  REQUIRE(r.memory.records("Farengar Secret-Fire")[0].end_reason == "A dragon attacked.");
  REQUIRE(contains(r.llm.requests().back().messages[1].content, "(A dragon attacked.)"));
  REQUIRE(r.memory.entries("Farengar Secret-Fire") == std::vector<std::string>{"They were interrupted by a dragon."});
}

TEST_CASE("game events: the last N go with the next message; 0 = every event") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.max_count_events = 0;
  r.start();
  for (int i = 1; i <= 7; ++i) r.post(GameEvent{"Event " + std::to_string(i) + "."});
  r.llm.say("Hm.");
  r.say("So?");
  REQUIRE(contains(r.last_prompt().back().content, "(Event 1.) (Event 2.)"));
  REQUIRE(contains(r.last_prompt().back().content, "(Event 7.) Dragonborn: So?"));
}

TEST_CASE("vanilla lines: only from participants; in the history, the prompt and the record; not voiced") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(VanillaLine{"Lydia", "I am sworn to carry your burdens.", ""}, "v");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.voice.spoken.empty());
  REQUIRE(r.conv->history().back().kind == "vanilla");
  r.post(VanillaLine{"Ulfric", "Skyrim belongs to the Nords!", ""}, "w");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.acks.back().why == "Ulfric is not a participant.");
  r.llm.say("Yes.");
  r.say("Follow me.");
  const auto p = r.last_prompt();
  REQUIRE(contains(p[p.size() - 2].content, "I am sworn to carry your burdens."));
  r.end();
  const auto rec = r.memory.records("Lydia")[0];
  REQUIRE(rec.lines[0].kind == "vanilla");
  REQUIRE(rec.lines[0].speaker == "Lydia");
}

// Duplicate names are refused (tests/unit/test_engine_duplicates.cpp); the old numbering of duplicates is gone.

TEST_CASE("dismissal in a group: that character says goodbye and leaves; the player cannot be dismissed") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  r.say("Goodbye, Farengar.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Safe travels"});
  REQUIRE(r.voice.spoken[0].speaker.name == "Farengar Secret-Fire");
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia"});
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.memory.records("Farengar Secret-Fire").size() == 1);
  // "bye Dragonborn" names the player: not a dismissal, an end keyword (the conversation ends).
  r.say("Bye Dragonborn");
  REQUIRE(r.phase() == Phase::Idle);
}
