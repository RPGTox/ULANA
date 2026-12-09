// The game interrupts ULANA's lines without ending the conversation. A line whose voice
// started is in the history; the lines that were going to be said after it are not.
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;

namespace {
bool in_history(const test::ConversationRig& r, const std::string& part) {
  for (const auto& e : r.overlay.entries)
    if (e.text.find(part) != std::string::npos) return true;
  return false;
}
bool in_prompt(const test::ConversationRig& r, const std::string& part) {
  for (const auto& m : r.last_prompt())
    if (m.content.find(part) != std::string::npos) return true;
  return false;
}
int sent(const test::ConversationRig& r, const std::string& type) {
  int n = 0;
  for (const auto& c : r.game.commands) n += c.type == type;
  return n;
}
// The game plays a line: handed over (npc_line), then heard (line_started).
void handed(test::ConversationRig& r, std::uint64_t id) {
  LineEventIn s{id, LineEventIn::Kind::Started, 2.0};
  s.heard_later = true;
  r.post(s);
}
void heard(test::ConversationRig& r, std::uint64_t id) { r.post(LineEventIn{id, LineEventIn::Kind::Heard, 0}); }
}  // namespace

TEST_CASE("interrupt_speech: the line being voiced stays in the history, the ones after it are dropped") {
  test::ConversationRig r;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("I am sworn to carry your burdens. Whiterun is that way, my Thane. Shall we go now?");
  r.say("Where is Whiterun?");
  REQUIRE(r.voice.spoken.size() >= 2);
  const auto first = r.voice.spoken[0].line_id;
  handed(r, first);
  REQUIRE_FALSE(in_history(r, "sworn to carry"));  // handed to the game, not voiced yet
  heard(r, first);
  REQUIRE(in_history(r, "sworn to carry"));  // its voice started: in the history (even if cut halfway)
  const auto stops = sent(r, "stop_speech");
  r.post(InterruptSpeech{"Dragonborn turned to Lydia and spoke to her."}, "i1");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);  // the conversation goes on
  REQUIRE(sent(r, "stop_speech") == stops + 1);
  REQUIRE(r.voice.stops.size() >= 1);
  // The rest of the reply never shows, even if the voice system reports about it later.
  r.post(LineEventIn{r.voice.spoken[1].line_id, LineEventIn::Kind::Started, 1.0});
  REQUIRE_FALSE(in_history(r, "Whiterun is that way"));
  r.llm.say("As you wish.");
  r.say("Let's go.");
  REQUIRE(in_prompt(r, "sworn to carry"));
  REQUIRE_FALSE(in_prompt(r, "Whiterun is that way"));
  REQUIRE_FALSE(in_prompt(r, "Shall we go now"));
  REQUIRE(in_prompt(r, "turned to Lydia"));  // the reason, as a game event
}

TEST_CASE("interrupt_speech before the first line is voiced: nothing of the reply is in the history") {
  test::ConversationRig r;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Greetings, my Thane. I have news.");
  r.say("Hello.");
  REQUIRE_FALSE(r.voice.spoken.empty());
  handed(r, r.voice.spoken[0].line_id);  // the game got it, its speaker is in a vanilla dialogue: never started
  r.post(InterruptSpeech{}, "i1");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);
  heard(r, r.voice.spoken[0].line_id);  // a late answer about a dropped line changes nothing
  REQUIRE_FALSE(in_history(r, "Greetings"));
  r.llm.say("Yes?");
  r.say("Lydia?");
  REQUIRE_FALSE(in_prompt(r, "Greetings"));
}

TEST_CASE("interrupt_speech while the model is still answering cancels the reply") {
  test::ConversationRig r;
  r.start();
  r.voice.autoplay = false;
  llm::FakeReply slow;
  slow.chunks = {"Long ago, in Skyrim, there was a dragon."};
  slow.hold = true;  // the model is still answering
  r.llm.script(slow, "reply");
  r.say("Tell me a story.");
  REQUIRE(r.phase() == Conversation::Phase::NpcTurn);
  REQUIRE(r.voice.spoken.empty());
  r.post(InterruptSpeech{}, "i1");
  REQUIRE(r.acks.back().done);
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);
  r.llm.release();  // what the model sends now is dropped
  r.engine.run_until_idle();
  REQUIRE(r.voice.spoken.empty());
  REQUIRE_FALSE(in_history(r, "Long ago"));
}

TEST_CASE("interrupt_speech when nothing is said, or with no conversation, is ignored") {
  test::ConversationRig r;
  r.post(InterruptSpeech{}, "i0");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.acks.back().code == codes::kNoConversation);
  r.start();
  r.voice.play_all();
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);
  r.post(InterruptSpeech{}, "i1");
  REQUIRE_FALSE(r.acks.back().done);
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);
}

TEST_CASE("interrupt_speech: a reaction that was waiting does not start; its events go with the next line") {
  test::ConversationRig r;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Hold on, my Thane.");
  r.say("What is it?");
  r.post(NpcReaction{"A wolf howls nearby.", false});  // waits for the end of the reply
  const auto requests = r.llm.requests().size();
  r.post(InterruptSpeech{}, "i1");
  REQUIRE(r.phase() == Conversation::Phase::PlayerTurn);
  REQUIRE(r.llm.requests().size() == requests);  // no reaction request
  r.llm.say("Yes.");
  r.say("Did you hear that?");
  REQUIRE(in_prompt(r, "wolf howls"));
}

TEST_CASE("ULANA plays the line: in the history when it starts, as before") {
  test::ConversationRig r;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Of course. Follow me.");
  r.say("Lead the way.");
  r.post(LineEventIn{r.voice.spoken[0].line_id, LineEventIn::Kind::Started, 1.0});
  REQUIRE(in_history(r, "Of course"));
}
