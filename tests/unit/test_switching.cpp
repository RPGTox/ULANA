// Switching the controlled character: roles rebuilt everywhere from the current participants (no old-role
// sentence left), the reminder on the first build only, the stream and stale lines dropped, lines of
// the player never spoken, one retry with the reminder then silence, debounce, no bio.
#include <catch2/catch_test_macros.hpp>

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
std::string all_text(const std::vector<llm::Message>& p) {
  std::string s;
  for (const auto& m : p) s += m.content + "\n";
  return s;
}
}  // namespace

TEST_CASE("A <-> B one-on-one: roles rebuilt, no event and no reaction, the reminder once, replies from A to B") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("I am sworn to carry your burdens.");
  r.say("Hello, Lydia.");
  REQUIRE(r.llm.requests().back().stop == std::vector<std::string>{"Dragonborn:"});

  r.post(to(test::ConversationRig::npc("Lydia")));
  settle(r);
  // A switch makes nobody react; the new player has the turn.
  REQUIRE(r.llm.request_count("reply") == 1);
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.conv->player_name() == "Lydia");
  REQUIRE(r.conv->participant_names() == std::vector<std::string>{"Dragonborn"});
  r.llm.say("Lydia, it is good to talk with you.");
  r.say("Shall we go?");
  REQUIRE(r.llm.request_count("reply") == 2);
  const auto req = r.llm.requests().back();
  REQUIRE(req.stop == std::vector<std::string>{"Lydia:"});
  const auto& p = req.messages;
  // Only the current roles: Dragonborn is the character, Lydia the one it talks with.
  REQUIRE(contains(p[0].content, "you are Dragonborn, and only Dragonborn. Lydia is someone else"));
  REQUIRE_FALSE(contains(p[0].content, "you are Lydia"));
  REQUIRE_FALSE(contains(p[0].content, "Dragonborn is someone else"));
  REQUIRE(contains(p[0].content, "Lydia is a female Nord. Dragonborn is a male Nord."));
  // The chat history: Lydia's earlier line is now a user line, Dragonborn's an assistant one.
  REQUIRE(p[1].role == llm::Message::Role::Assistant);
  REQUIRE(p[1].content == "Dragonborn: Hello, Lydia.");
  REQUIRE(p[2].role == llm::Message::Role::User);
  REQUIRE(p[2].content == "Lydia: I am sworn to carry your burdens.");
  // A swap between two participants is no event; the reminder on the first build.
  REQUIRE(p.back().content == "Lydia: Shall we go? (Lydia is now the one talking to you. Start your reply with \"Dragonborn:\".)");
  REQUIRE_FALSE(contains(all_text(p), "steps back"));
  REQUIRE(r.voice.spoken.back().speaker.name == "Dragonborn");
  REQUIRE(r.phase() == Phase::PlayerTurn);
  // The reminder is gone from the next prompt.
  r.llm.say("Of course.");
  r.say("Who am I?");
  REQUIRE(r.last_prompt().back().content == "Lydia: Who am I?");
  REQUIRE_FALSE(contains(all_text(r.last_prompt()), "Lydia is now the one talking to you."));
  // And back: B -> A.
  r.post(to(test::ConversationRig::npc("Dragonborn", "Nord", "male")));
  settle(r);
  REQUIRE(r.conv->player_name() == "Dragonborn");
  r.llm.say("Welcome back.");
  r.say("I am back.");
  REQUIRE(contains(r.last_prompt()[0].content, "you are Lydia, and only Lydia. Dragonborn is someone else"));
}

TEST_CASE("A -> B -> C -> A in a group: only the current roles everywhere, memories included") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.memory.add_entries({{"Lydia", {"Lydia guarded the hold."}}});
  r.memory.add_entries({{"Dragonborn", {"Dragonborn slew a dragon."}}});
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  r.llm.say("Lydia: Hello. Farengar Secret-Fire: Greetings.");
  r.say("Hello both.");
  struct Step {
    CharacterFacts who;
    std::string player;
    std::vector<std::string> npcs;
  };
  const std::vector<Step> steps = {
      {test::ConversationRig::npc("Lydia"), "Lydia", {"Farengar Secret-Fire", "Dragonborn"}},  // join order
      {farengar(), "Farengar Secret-Fire", {"Lydia", "Dragonborn"}},
      {test::ConversationRig::npc("Dragonborn", "Nord", "male"), "Dragonborn", {"Lydia", "Farengar Secret-Fire"}},
  };
  for (const auto& s : steps) {
    INFO(s.player);
    r.post(to(s.who));
    settle(r);
    REQUIRE(r.conv->player_name() == s.player);
    r.llm.say(s.npcs[0] + ": Yes.");
    r.say("Go on.");
    const auto p = r.last_prompt();
    const std::string sys = p[0].content;
    REQUIRE(contains(sys, s.player + " is someone else"));
    REQUIRE(contains(sys, "you can only respond as " + s.npcs[0] + " and " + s.npcs[1]));
    for (const auto& n : s.npcs) REQUIRE_FALSE(contains(sys, n + " is someone else"));
    // Memories: only the NPCs' (the player's own memory is not in the prompt).
    REQUIRE_FALSE(contains(sys, s.player + " remembers"));
    // Chat roles: every line of the player is a user message, every other line an assistant one.
    for (const auto& m : p) {
      if (m.role == llm::Message::Role::Assistant) REQUIRE_FALSE(m.content.starts_with(s.player + ":"));
    }
    REQUIRE(r.voice.spoken.back().speaker.name != s.player);
  }
}

TEST_CASE("debounce: a switch and back within the delay changes nothing") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(to(test::ConversationRig::npc("Lydia")));
  r.clock.advance(500ms);
  r.engine.run_until_idle();
  r.post(to(test::ConversationRig::npc("Dragonborn", "Nord", "male")));
  settle(r);
  REQUIRE(r.conv->player_name() == "Dragonborn");
  REQUIRE(r.llm.request_count() == 0);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("a switch during a reply: the stream and queued lines are dropped, a fresh request follows") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  llm::FakeReply held;
  held.chunks = {"Let me tell you about Whiterun. It is old. ", "Dragonborn, you know it well."};
  held.hold = true;
  r.llm.script(held, "reply");
  r.say("Tell me about Whiterun.");
  r.llm.release(1);
  r.engine.run_until_idle();
  const std::size_t before = r.voice.spoken.size();
  REQUIRE(before >= 1);
  r.voice.autoplay = true;
  r.post(to(test::ConversationRig::npc("Lydia")));
  settle(r);
  REQUIRE(r.voice.stops == std::vector<std::string>{"*"});
  r.llm.release();  // the old stream: cancelled, delivers nothing
  r.engine.run_until_idle();
  REQUIRE(r.phase() == Phase::PlayerTurn);  // no reaction: Lydia's turn
  REQUIRE(r.voice.spoken.size() == before);
  r.llm.say("Lydia, what now?");
  r.say("Let us go.");
  REQUIRE(r.voice.texts().back() == "Lydia, what now?");
  REQUIRE(r.voice.spoken.back().speaker.name == "Dragonborn");
  // Only lines that started reached the history: nothing of the dropped reply.
  for (const auto& l : r.conv->history()) REQUIRE(l.text != "It is old.");
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("pending input is dropped by a switch") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.allow_interruption = false;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Hmm.");
  r.say("First.");
  r.say("A line waiting for the turn.");
  r.voice.autoplay = true;
  r.llm.say("Yes, Lydia?");
  const int cancels = r.mic.cancels;
  r.post(to(test::ConversationRig::npc("Lydia")));
  settle(r);
  REQUIRE(r.mic.cancels > cancels);
  for (const auto& l : r.conv->history()) REQUIRE(l.text != "A line waiting for the turn.");
}

TEST_CASE("keep other lines: only the new player's queued lines go") {
  test::ConversationRig r;
  r.st.switch_keep_other_lines = true;
  r.st.player_speaks_first = true;
  r.start({test::ConversationRig::npc("Lydia"), farengar()});
  r.voice.autoplay = false;
  r.llm.say("Lydia: One. Farengar Secret-Fire: Two words here.");
  r.say("Speak.");
  REQUIRE(r.voice.spoken.size() == 2);
  r.post(to(test::ConversationRig::npc("Lydia")));
  settle(r);
  REQUIRE(r.voice.stops == std::vector<std::string>{"Lydia"});
  REQUIRE(r.phase() == Phase::NpcTurn);  // Farengar's line still plays
  r.voice.autoplay = true;
  r.voice.play(r.voice.spoken[1].line_id);
  r.engine.run_until_idle();
  REQUIRE(r.llm.request_count("reply") == 1);  // no reaction to the switch
  REQUIRE(r.phase() == Phase::PlayerTurn);     // then Lydia's turn
}

TEST_CASE("lines of the player are never spoken: one retry with the reminder, then silence") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Dragonborn: I will do it myself.");
  r.llm.say("Dragonborn: Still me.");
  r.say("Lydia, open the door.");
  REQUIRE(r.voice.spoken.empty());
  REQUIRE(r.llm.request_count("reply") == 2);
  REQUIRE(r.last_prompt().back().content == "Dragonborn: Lydia, open the door. (Never speak as Dragonborn. Start your reply with \"Lydia:\".)");
  REQUIRE(r.phase() == Phase::PlayerTurn);  // silence this turn
  // A good retry is spoken.
  r.llm.say("Dragonborn: Me again.");
  r.llm.say("As you wish.");
  r.say("Please.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"As you wish."});
}

TEST_CASE("a switch to a character with no biography works with the generic one") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.post(to(test::ConversationRig::npc("Bandit", "Redguard", "male"), true));
  settle(r);
  REQUIRE(r.conv->player_name() == "Bandit");
  REQUIRE(r.voice.spoken.empty());  // nobody reacts to the switch
  r.llm.say("Who are you?");
  r.say("Hand over your gold.");
  REQUIRE(contains(r.last_prompt()[0].content, "Bandit"));
  // Stepping in is an event of the next message (it was not in the conversation).
  REQUIRE(contains(r.last_prompt().back().content, "Bandit steps in"));
  REQUIRE(r.voice.texts().back() == "Who are you?");
}

TEST_CASE("an empty answer (the reply cut at once by the player's stop string) is asked again with the reminder") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.script(llm::FakeReply{{}, llm::Error{llm::Error::Code::Empty, 0, "empty answer"}}, "reply");
  r.llm.say("As you wish.");
  r.say("Lydia, open the door.");
  REQUIRE(r.llm.request_count("reply") == 2);
  REQUIRE(r.last_prompt().back().content == "Dragonborn: Lydia, open the door. (Never speak as Dragonborn. Start your reply with \"Lydia:\".)");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"As you wish."});  // no error line
}
