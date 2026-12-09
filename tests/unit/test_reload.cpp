// context-full reload.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
std::string long_answer(int i) {
  std::string s = "Answer " + std::to_string(i);
  for (int w = 0; w < 60; ++w) s += " and more words";
  return s + ".";
}
// Talks until the conversation is reloaded; returns how many exchanges it took.
int talk_until_reload(test::ConversationRig& r) {
  for (int i = 0; i < 40; ++i) {
    r.llm.say(long_answer(i));
    r.say("Question " + std::to_string(i) + ".");
    if (r.llm.request_count("summary") > 0) return i + 1;
  }
  return -1;
}
bool contains(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
}  // namespace

TEST_CASE("context full: collecting thoughts, saved for everyone, history cut, no double save") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_size = 4000;
  r.llm.say("Lydia and the Dragonborn talked at length.", "summary");
  r.start();
  const int exchanges = talk_until_reload(r);
  REQUIRE(exchanges > 1);

  // The last NPC said the collecting-thoughts line; it is not in the history.
  REQUIRE(contains(r.voice.texts(), "I need to gather my thoughts for a moment"));
  for (const auto& l : r.conv->history()) REQUIRE(l.text != "I need to gather my thoughts for a moment");

  // Saved for everyone, then the reply went on with the new memory in the prompt.
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"Lydia and the Dragonborn talked at length."});
  REQUIRE(r.memory.entries("Dragonborn") == std::vector<std::string>{"Lydia and the Dragonborn talked at length."});
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.voice.texts().back() == long_answer(exchanges - 1));
  REQUIRE(r.last_prompt()[0].content.find("Lydia and the Dragonborn talked at length.") != std::string::npos);

  // History cut to the newest lines within 10 % of the context.
  int tokens = 0;
  for (const auto& l : r.conv->history())
    if (l.summarized) tokens += r.tokens.estimate(l.text);
  REQUIRE(tokens <= 400);
  REQUIRE(r.conv->history().size() < std::size_t(exchanges) * 2);

  // The end saves only what came after the reload.
  r.llm.say("They said goodbye.", "summary");
  r.end("");
  const auto recs = r.memory.records("Lydia");
  REQUIRE(recs.size() == 2);
  REQUIRE(recs[0].lines.size() == std::size_t(exchanges) * 2 - 1);  // the last question was asked before the reload
  for (const auto& l : recs[1].lines) REQUIRE(l.text.find("Question 0.") == std::string::npos);
  REQUIRE(recs[1].lines.size() == 1);  // the answer given after the reload
}

TEST_CASE("Save memories off: the history is still cut, nothing is written") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.context_size = 4000;
  r.st.save_memories_one_on_one = r.st.save_memories_group = false;
  r.start();
  int i = 0;
  std::size_t longest = 0;
  for (; i < 40; ++i) {
    r.llm.say(long_answer(i));
    r.say("Question " + std::to_string(i) + ".");
    if (contains(r.voice.texts(), "I need to gather my thoughts for a moment")) break;
    longest = std::max(longest, r.conv->history().size());
  }
  REQUIRE(i < 40);
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.conv->history().size() < longest);
  REQUIRE(r.memory.entries("Lydia").empty());
  REQUIRE(r.llm.request_count("summary") == 0);
}
