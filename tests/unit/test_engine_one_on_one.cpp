// One-on-one conversations end to end with FakeLlm.
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "engine_test_rig.hpp"

using namespace ulana;
using namespace ulana::engine;
using Phase = Conversation::Phase;

namespace {
bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("greeting: the player's hello goes first, the reply is spoken, then the player's turn") {
  test::ConversationRig r;
  r.llm.say("I am sworn to carry your burdens. What do you need, my Thane?");
  r.start();
  const auto p = r.last_prompt();
  REQUIRE(p.size() == 2);
  REQUIRE(p[0].role == llm::Message::Role::System);
  REQUIRE(contains(p[0].content, "Lydia is the housecarl of Lydia's Thane."));  // {name} replaced
  REQUIRE(p[1].content == "Dragonborn: Hello Lydia.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"I am sworn to carry your burdens.", "What do you need, my Thane?"});
  REQUIRE(r.voice.spoken[0].speaker.name == "Lydia");
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.overlay.statuses.back().status == Status::YourTurn);
  // History: the greeting (made by ULANA) and the two spoken lines.
  REQUIRE(r.conv->history().size() == 3);
  REQUIRE(r.conv->history()[0].generated);
  REQUIRE(r.overlay.subtitles.front() == "Lydia: I am sworn to carry your burdens.");
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Lydia"});
  REQUIRE(r.engine.snapshot()->player == "Dragonborn");
  REQUIRE(r.game.commands.front().type == "conversation_started");
}

TEST_CASE("no greeting / player speaks first: the player's turn at once") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.llm.request_count() == 0);
  r.llm.say("Yes, my Thane.");
  r.say("Follow me.");
  REQUIRE(r.last_prompt().back().content == "Dragonborn: Follow me.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Yes, my Thane."});
  // The next prompt holds the reply with its speaker's name.
  r.llm.say("As you wish.");
  r.say("Wait here.");
  const auto p = r.last_prompt();
  REQUIRE(p[p.size() - 2].content == "Lydia: Yes, my Thane.");
  REQUIRE(p.back().content == "Dragonborn: Wait here.");
}

TEST_CASE("the first line is spoken while the model still writes; the turn waits for the last line") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  llm::FakeReply reply;
  reply.chunks = {"I am sworn to carry your burdens. ", "Where do we go now?"};
  reply.hold = true;
  r.llm.script(reply, "reply");
  r.say("Lydia, come with me.");
  REQUIRE(r.phase() == Phase::NpcTurn);
  REQUIRE(r.overlay.statuses.back().status == Status::Thinking);
  r.llm.release(1);
  r.engine.run_until_idle();
  // Waits for the next character: "burdens. " is followed by nothing yet.
  r.llm.release(1);  // second chunk + done
  r.engine.run_until_idle();
  REQUIRE(r.voice.spoken.size() == 2);
  REQUIRE(r.phase() == Phase::NpcTurn);  // the stream is done, the lines are not
  r.voice.play_all();
  r.engine.run_until_idle();
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("the first sentence goes out before the stream ends") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  llm::FakeReply reply;
  reply.chunks = {"I am sworn to carry your burdens. W", "here do we go now?"};
  reply.hold = true;
  r.llm.script(reply, "reply");
  r.say("Lydia, come with me.");
  r.llm.release(1);
  r.engine.run_until_idle();
  REQUIRE(r.llm.held() == 1);
  REQUIRE(r.voice.texts() == std::vector<std::string>{"I am sworn to carry your burdens."});
  r.llm.release();
  r.engine.run_until_idle();
  REQUIRE(r.voice.texts().size() == 2);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("a line enters the history when its voice line starts; dropped lines never do") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("I will guard you. Nobody will pass.");
  r.say("Guard the door.");
  REQUIRE(r.voice.spoken.size() == 2);
  REQUIRE(r.conv->history().size() == 1);  // only the player's line
  r.post(LineEventIn{r.voice.spoken[0].line_id, LineEventIn::Kind::Started, 1});
  REQUIRE(r.conv->history().size() == 2);
  r.post(LineEventIn{r.voice.spoken[0].line_id, LineEventIn::Kind::Finished, 1});
  r.post(LineEventIn{r.voice.spoken[1].line_id, LineEventIn::Kind::Dropped, 0});
  REQUIRE(r.conv->history().size() == 2);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("lines under 3 characters are not spoken") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.number_words_tts = 1;
  r.start();
  r.llm.say("I. Will follow you.");
  r.say("Come.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Will follow you."});
}

TEST_CASE("the reply stops when the model writes the player's line") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("As you wish. Dragonborn: Thank you, Lydia. Lydia: You are welcome.");
  r.say("Carry this.");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"As you wish."});
  REQUIRE(r.phase() == Phase::PlayerTurn);
  // Only what was spoken is in the history.
  REQUIRE(r.conv->history().back().text == "As you wish.");
}

TEST_CASE("unknown character: generic bio, still talks") {
  test::ConversationRig r;
  r.llm.say("What do you want?");
  r.start({test::ConversationRig::npc("Bandit Chief", "[Race <RedguardRace (00013748)>]", "male")});
  const auto p = r.last_prompt();
  REQUIRE(contains(p[0].content, "You are a male Redguard Bandit Chief."));
  REQUIRE(r.voice.texts() == std::vector<std::string>{"What do you want?"});
}

TEST_CASE("an edited override is used at the next reply") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Yes.");
  r.say("Hello.");
  REQUIRE(contains(r.last_prompt()[0].content, "Lydia is the housecarl"));
  r.sp.fs.seed(P("D:/r/user/games/skyrim_se/character_overrides/lydia.csv"), "name,bio\nLydia,Lydia loves cheese.\n");
  r.llm.say("Cheese.");
  r.say("What do you like?");
  REQUIRE(contains(r.last_prompt()[0].content, "Lydia loves cheese."));
}

TEST_CASE("end: summary for everyone; the next conversation sees the memory") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Answer number " + std::to_string(i) + ".");
    r.say("Question number " + std::to_string(i) + ".");
  }
  r.llm.say("Dragonborn asked Lydia three questions.", "summary");
  r.end("Dragonborn left.");
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE_FALSE(r.conv->summarizing());
  REQUIRE(r.memory.entries("Lydia") == std::vector<std::string>{"Dragonborn asked Lydia three questions."});
  REQUIRE(r.memory.entries("Dragonborn") == std::vector<std::string>{"Dragonborn asked Lydia three questions."});
  REQUIRE(r.overlay.noticed("Dragonborn left."));
  const auto recs = r.memory.records("Lydia");
  REQUIRE(recs.size() == 1);
  REQUIRE(recs[0].end_reason == "Dragonborn left.");
  REQUIRE(recs[0].lines.size() == 6);
  // The summary request got the transcript.
  const auto reqs = r.llm.requests();
  REQUIRE(contains(reqs.back().messages[1].content, "Dragonborn: Question number 0."));

  r.llm.say("Welcome back.");
  r.st.player_speaks_first = false;
  r.start();
  REQUIRE(contains(r.last_prompt()[0].content, "Dragonborn asked Lydia three questions."));
}

TEST_CASE("a start during the summary waits for it") {
  test::ConversationRig r;
  std::vector<std::function<void()>> jobs;
  // Rebuild the conversation with a background runner the test controls.
  ConversationDeps d{r.engine, r.llm, *r.sp.parts, r.tokens, r.profile, r.memory, r.summarizer, r.voice, r.overlay};
  d.settings = [&r] { return r.st; };
  d.background = [&jobs](std::function<void()> j) { jobs.push_back(std::move(j)); };
  Conversation conv(std::move(d));
  r.engine.set_logic(&conv);
  r.st.player_speaks_first = true;
  r.start();
  r.end();
  REQUIRE(conv.summarizing());
  r.start();
  REQUIRE(r.engine.deferred_count() == 1);
  REQUIRE(conv.phase() == Phase::Idle);
  jobs.front()();
  r.engine.run_until_idle();
  REQUIRE(r.engine.deferred_count() == 0);
  REQUIRE(conv.phase() == Phase::PlayerTurn);
  r.engine.set_logic(r.conv.get());
}

TEST_CASE("a start while a conversation runs ends and saves it first") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.say("Hm, yes.");
  r.say("Hi.");
  r.start({test::ConversationRig::npc("Farengar Secret-Fire", "Nord", "male")});
  REQUIRE(r.phase() == Phase::PlayerTurn);
  REQUIRE(r.memory.records("Lydia").size() == 1);
  REQUIRE(r.engine.snapshot()->participants == std::vector<std::string>{"Farengar Secret-Fire"});
}

TEST_CASE("model failure: the error line is said (not in the history), a notice, the player's turn") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.llm.script({{}, llm::Error{llm::Error::Code::Network, 0, "connection refused"}}, "reply");
  r.say("Hello?");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"I can't find the right words at the moment."});
  REQUIRE(r.overlay.noticed("connection refused"));
  REQUIRE(r.conv->history().size() == 1);
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

// ---- player input during speech, end keywords ----------------------------------------------------

TEST_CASE("interruption: speech and stream stop, queued lines dropped, \"Interrupting...\" goes with the line") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  llm::FakeReply reply;
  reply.chunks = {"Let me tell you a long story. It began in Riften. ", "Then"};
  reply.hold = true;
  r.llm.script(reply, "reply");
  r.say("Tell me a story.");
  r.llm.release(1);
  r.engine.run_until_idle();
  REQUIRE(r.voice.spoken.size() == 2);
  r.post(LineEventIn{r.voice.spoken[0].line_id, LineEventIn::Kind::Started, 1});
  r.llm.say("Of course.");
  r.voice.autoplay = true;
  r.say("Stop, Lydia.");
  REQUIRE(r.voice.stops == std::vector<std::string>{"*"});
  // The line heard stays; the queued one is dropped.
  const auto p = r.last_prompt();
  REQUIRE(p[p.size() - 2].content == "Lydia: Let me tell you a long story.");
  REQUIRE(p.back().content == "(Interrupting...) Dragonborn: Stop, Lydia.");
  r.llm.release();  // the cancelled stream delivers nothing more
  r.engine.run_until_idle();
  REQUIRE(r.voice.texts().back() == "Of course.");
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("no interruption: the line waits for the player's turn (one line at most)") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.allow_interruption = false;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("I am listening.");
  r.say("Lydia?");
  REQUIRE(r.phase() == Phase::NpcTurn);
  r.post(PlayerLine{"Follow me.", false}, "a");
  r.post(PlayerLine{"And hurry.", false}, "b");
  REQUIRE(r.acks.size() == 2);
  REQUIRE(r.acks[0].done);
  REQUIRE(r.acks[1].id == "b");
  REQUIRE_FALSE(r.acks[1].done);
  REQUIRE(r.voice.stops.empty());
  r.llm.say("Right behind you.");
  r.voice.autoplay = true;
  r.voice.play_all();
  r.engine.run_until_idle();
  REQUIRE(r.last_prompt().back().content == "Dragonborn: Follow me.");
  REQUIRE(r.phase() == Phase::PlayerTurn);
}

TEST_CASE("end keyword: goodbye line, then the end; the player's goodbye is not summarized") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.say("Good-bye!");
  REQUIRE(r.llm.request_count("reply") == 0);
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Safe travels"});
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE(r.memory.records("Lydia").size() == 1);
  REQUIRE(r.memory.records("Lydia")[0].lines.empty());
  REQUIRE(r.mic.cancels >= 1);
}

TEST_CASE("end keywords: words, not parts of words; dismissal by name") {
  REQUIRE(has_end_keyword("Bye.", {"bye"}));
  REQUIRE(has_end_keyword("Well, good-bye then", {"good-bye"}));
  REQUIRE_FALSE(has_end_keyword("I bought a byegone sword", {"bye"}));
  REQUIRE(has_end_keyword("Good bye", {"good bye"}));
  REQUIRE_FALSE(has_end_keyword("This is good to buy now", {"good to buy"}));
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.say("Bye Lydia");
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Safe travels"});
  REQUIRE(r.phase() == Phase::Idle);
}

TEST_CASE("end request: stops speech at once, no goodbye; ignored when nothing runs") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Let me think about it.");
  r.say("Well?");
  r.end("The game closed.");
  REQUIRE(r.voice.stops == std::vector<std::string>{"*"});
  REQUIRE(r.voice.texts() == std::vector<std::string>{"Let me think about it."});
  REQUIRE(r.phase() == Phase::Idle);
  r.post(EndConversation{""}, "e");
  REQUIRE(r.acks.back().id == "e");
  REQUIRE_FALSE(r.acks.back().done);
  r.post(PlayerLine{"Hello?", false}, "p");
  REQUIRE_FALSE(r.acks.back().done);
}

TEST_CASE("game events go with the next player line (max count, latest kept)") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.max_count_events = 2;
  r.start();
  r.post(GameEvent{"A wolf howls."});
  r.post(GameEvent{"It starts to rain."});
  r.post(GameEvent{"Dragonborn drew an Iron Sword."});
  r.llm.say("Careful.");
  r.say("What was that?");
  REQUIRE(r.last_prompt().back().content == "(It starts to rain.) (Dragonborn drew an Iron Sword.) Dragonborn: What was that?");
}

TEST_CASE("Save memories off: existing memories are read, nothing new is written") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Answer number " + std::to_string(i) + ".");
    r.say("Question number " + std::to_string(i) + ".");
  }
  r.llm.say("Dragonborn asked Lydia three questions.", "summary");
  r.end("");
  REQUIRE(r.memory.entries("Lydia").size() == 1);

  r.st.save_memories_one_on_one = r.st.save_memories_group = false;
  r.llm.say("Welcome back.");
  r.st.player_speaks_first = false;
  r.start();
  REQUIRE(contains(r.last_prompt()[0].content, "Dragonborn asked Lydia three questions."));  // still read
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Again " + std::to_string(i) + ".");
    r.say("More " + std::to_string(i) + ".");
  }
  const auto summaries = r.llm.request_count("summary");
  r.end("");
  REQUIRE(r.phase() == Phase::Idle);
  REQUIRE_FALSE(r.conv->summarizing());
  REQUIRE(r.llm.request_count("summary") == summaries);
  REQUIRE(r.memory.entries("Lydia").size() == 1);
  REQUIRE(r.memory.records("Lydia").size() == 1);
}

TEST_CASE("Turn thinking off: replies and summaries carry the editable thinking_off part") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.thinking_off = true;
  r.start();
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
  r.llm.say("A summary.", "summary");
  r.end("");
  bool reply = false, summary = false;
  for (const auto& q : r.llm.requests()) {
    if (q.conn.system_suffix != "detailed thinking off\n/no_think") continue;
    if (q.tag == "reply") reply = true;
    if (q.tag == "summary") summary = true;
  }
  REQUIRE(reply);
  REQUIRE(summary);
}

TEST_CASE("Save memories: one switch per conversation type") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.save_memories_one_on_one = false;  // groups still saved
  r.start();
  for (int i = 0; i < 3; ++i) {
    r.llm.say("Answer " + std::to_string(i) + ".");
    r.say("Question " + std::to_string(i) + ".");
  }
  r.end("");
  REQUIRE(r.memory.entries("Lydia").empty());
  REQUIRE(r.memory.records("Lydia").empty());
}

TEST_CASE("memories too long, end_conversation mode: the conversation ends, saved, with a notice; never condensed") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.st.memory_end_mode = true;
  r.st.memory_end_tokens = 200;
  r.summarizer.set_context({}, {}, [] {
    memory::SummarySettings s;
    s.condense = false;
    s.min_messages = 1;
    return s;
  }());
  REQUIRE(r.memory.add_entries({{"Lydia", {std::string(500, 'm')}}}));  // about 140 tokens of memories
  r.start();
  r.llm.say("Hello there, my thane, what a fine day for a long walk.");
  r.say("Tell me a long story about your sword and your shield and your house.");
  r.llm.say("It ends here.");
  r.say(std::string(300, 'x'));  // the conversation passes the limit before this reply
  REQUIRE(r.phase() == Phase::Idle);
  bool told = false;
  for (const auto& n : r.overlay.notices) told = told || n.text.find("memories are full") != std::string::npos;
  REQUIRE(told);
  REQUIRE(r.memory.records("Lydia").size() == 1);  // saved and remembered
}

TEST_CASE("a line the game plays: its subtitle waits for the game's start (Heard); player_line carries its line_id") {
  test::ConversationRig r;
  r.st.player_speaks_first = true;
  r.start();
  r.voice.autoplay = false;
  r.llm.say("Yes, my Thane.");
  r.say("Follow me.");
  REQUIRE(r.voice.spoken.size() == 1);
  // The player's line went to the game with the id the app voices it under.
  bool player_line = false;
  for (const auto& c : r.game.commands)
    if (c.type == "player_line") {
      const auto j = nlohmann::json::parse(c.json);
      REQUIRE(j["text"] == "Follow me.");
      REQUIRE(j.contains("line_id"));
      player_line = true;
    }
  REQUIRE(player_line);
  const auto id = r.voice.spoken[0].line_id;
  const auto before = r.overlay.subtitles.size();
  LineEventIn started{id, LineEventIn::Kind::Started, 1};
  started.heard_later = true;
  r.post(started);
  REQUIRE(r.overlay.subtitles.size() == before);  // handed to the game, not heard yet
  bool npc_line = false;
  for (const auto& c : r.game.commands) npc_line = npc_line || c.type == "npc_line";
  REQUIRE(npc_line);  // the game gets the line (it plays it)
  r.post(LineEventIn{id, LineEventIn::Kind::Heard, 0});
  REQUIRE(r.overlay.subtitles.size() == before + 1);
  REQUIRE(r.overlay.subtitles.back() == "Lydia: Yes, my Thane.");
  r.post(LineEventIn{id, LineEventIn::Kind::Heard, 0});
  REQUIRE(r.overlay.subtitles.size() == before + 1);  // once
}

TEST_CASE("no conversation: the player's line still goes to the game (so it can be voiced); no one answers") {
  test::ConversationRig r;
  r.say("Anyone here?");
  std::optional<nlohmann::json> sent;
  for (const auto& c : r.game.commands)
    if (c.type == "player_line") sent = nlohmann::json::parse(c.json);
  REQUIRE(sent);
  REQUIRE((*sent)["text"] == "Anyone here?");
  REQUIRE((*sent)["speaker"] == "Dragonborn");
  REQUIRE(sent->contains("line_id"));
  REQUIRE(r.llm.request_count() == 0);
}
