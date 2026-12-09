// Edge cases of the specification ("Edge Cases") through a whole conversation. The file-name
// rule and the quarantine of a corrupt conversations.json are unit-tested in test_memory_store.cpp;
// here they are checked through the engine too.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/fs/quarantine.hpp"
#include "core/memory/file_name_rule.hpp"
#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
llm::Error down() { return llm::Error{llm::Error::Code::Network, 0, "Could not connect to server"}; }
}  // namespace

TEST_CASE("the LLM is down at the start: an error line and a notice, then the player's turn; it works once back") {
  test::ConversationRig r;
  r.st.retries = 0;
  r.llm.script(llm::FakeReply{{}, down()}, "reply");  // the greeting fails
  r.start();
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.overlay.noticed("The model could not answer: Could not connect to server"));
  REQUIRE(r.voice.texts().size() == 1);  // the error line (a system line)
  for (const auto& l : r.conv->history()) REQUIRE(l.kind != "system");  // never in the history
  r.llm.say("There you are.");
  r.say("Can you hear me now?");
  REQUIRE(r.voice.texts().back() == "There you are.");
}

TEST_CASE("a slow first word: the character shows as thinking, and the player can end meanwhile") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  llm::FakeReply slow;
  slow.chunks = {"Hmm, let me think."};
  slow.hold = true;
  r.llm.script(slow, "reply");
  r.say("What do you know about dragons?");
  REQUIRE(r.phase() == Phase::NpcTurn);
  REQUIRE(r.overlay.statuses.back().status == Status::Thinking);
  REQUIRE(r.overlay.statuses.back().who == "Lydia");
  r.end("");
  REQUIRE(r.phase() == Phase::Idle);
  r.llm.release();  // the late answer finds no conversation: nothing is spoken
  r.engine.run_until_idle();
  for (const auto& t : r.voice.texts()) REQUIRE(t != "Hmm, let me think.");
}

TEST_CASE("a very long player line is cut at a whole character, with a notice") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  std::string pasted;
  for (std::size_t i = 0; i < kMaxPlayerLineChars + 200; ++i) pasted += "\xC3\xA9";  // é: two bytes each
  r.llm.say("That is a lot.");
  r.say(pasted);
  const auto& sent = r.conv->history().front().text;
  REQUIRE(sent.size() == kMaxPlayerLineChars * 2);  // whole characters only
  REQUIRE(r.overlay.noticed("only its first 1000 characters are sent"));
  REQUIRE(r.voice.texts().back() == "That is a lot.");
  // A line under the limit is untouched, with no notice.
  r.overlay.notices.clear();
  r.llm.say("Yes.");
  r.say("Short.");
  REQUIRE(r.overlay.notices.empty());
}

TEST_CASE("an unknown variable in an edited part is never sent") {
  test::ConversationRig r;
  r.sp.parts->set_override("world_context_header", "Around {nobody_knows_this}:");
  r.st.player_speaks_first = true;
  r.start();
  r.post(ContextUpdate{"", {ContextBlock{"news", "Snow falls.", 50, ContextBlock::Ttl::Conversation}}});
  r.llm.say("Brr.");
  r.say("Cold?");
  const std::string sys = r.last_prompt()[0].content;
  REQUIRE(sys.find("Around :") != std::string::npos);
  REQUIRE(sys.find("nobody_knows_this") == std::string::npos);
}

TEST_CASE("names with characters not allowed in folder names are refused from every source") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  const std::string bad = "Gr\xC3\xA9gor: the <Brave>?";
  r.post(StartConversation{{test::ConversationRig::npc(bad, "Nord", "male")}, ""}, "start-1");
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(r.overlay.noticed("cannot contain : < > ?"));
  REQUIRE_FALSE(r.acks.empty());
  REQUIRE(r.acks.back().done == false);
  REQUIRE(r.acks.back().why.find("cannot be used") != std::string::npos);

  // A conversation runs: an add or a switch with such a name is refused, the conversation goes on.
  r.start();
  REQUIRE(r.phase() == Phase::PlayerTurn);
  r.post(AddCharacter{test::ConversationRig::npc("Guard|2"), ""});
  REQUIRE(r.conv->participant_names() == std::vector<std::string>{"Lydia"});
  PlayerChanged pc;
  pc.new_player = test::ConversationRig::npc("Who*Am*I");
  pc.new_player.is_player = true;
  r.post(pc);
  REQUIRE(r.conv->player_name() == "Dragonborn");
  // A remember event skips the refused name, keeps the others.
  r.post(RememberEvent{{"Lydia", "Bad/Name"}, "A dragon flew over.", false});
  REQUIRE_FALSE(r.sp.fs.exists(r.memory.world_dir() / "characters" / "Bad_Name"));
  r.end("");

  // The player name from the settings follows the same rule.
  r.st.player_name = "Player?";
  r.start();
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(r.overlay.noticed("\"Player?\" cannot be used"));
}

TEST_CASE("the name rule: what is refused, what is accepted") {
  REQUIRE(memory::forbidden_in_name("Astarion").empty());
  REQUIRE(memory::forbidden_in_name("Lae'zel").empty());
  REQUIRE(memory::forbidden_in_name("Gr\xC3\xA9gor of the Vale").empty());  // accents and spaces are fine
  REQUIRE(memory::forbidden_in_name("a:b?a:b") == ":?");
  REQUIRE(memory::forbidden_in_name("tab\there") == "^");
  REQUIRE(memory::name_refusal("x/y").find("cannot contain /") != std::string::npos);
  REQUIRE(memory::name_refusal("ok").empty());
}

TEST_CASE("a corrupt conversations.json: moved aside, never overwritten, the conversation is still saved") {
  test::ConversationRig r;
  const auto file = r.memory.character_dir("Lydia") / "conversations.json";
  r.sp.fs.seed(file, "[{ broken");
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Hello.");
  r.say("Hi.");
  r.end("");
  REQUIRE(r.memory.records("Lydia").size() == 1);  // a new file with this conversation
  const auto aside = quarantine_name(file, r.clock.local_now());
  REQUIRE(r.sp.fs.exists(aside));
  REQUIRE(*r.sp.fs.read_text(aside) == "[{ broken");
}
