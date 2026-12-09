// Greeting commonalities filter.
#include <catch2/catch_test_macros.hpp>

#include "core/llm/sentence_stream.hpp"

using namespace ulana::llm;

namespace {
const std::vector<std::string> kTimeGap = {
    "It's been a while.",
    "Nolan! It's been a while.",
    "It\xE2\x80\x99s been a while.",
    "Ah, Nolan, it has been too long, my friend.",
    "It's been a while since we've spoken.",
    "It's been a while since I last saw you.",
    "It's been a while since we spent an evening like this.",
    "It's been a while since we were last in Solitude.",
    "Been a long time since we met.",
    "It's been weeks since we last spoke.",
    "Long time no see.",
    "I haven't seen you in ages.",
    "Haven't seen you for a while.",
    "Hey Nolan, haven't seen you around The Winking Skeever much lately.",
    "Ah, Namador! It's been a while since you've stopped by.",
    "Hello Nolan. It's been some time since our paths crossed, hasn't it?",
    "It's been ages since I've seen you in Whiterun.",
    "Where have you been?",
    "Where've you been keeping yourself, boss?",
    "You're back, then.",
    "Back so soon?",
};
const std::vector<std::string> kPurpose = {
    "What brings you to Riften?",
    "So, what is it that brings you to our city?",
    "Tell me, stranger, what brings you to Solitude?",
    "What brought you here?",
    "What brings a fine Nord like yourself to this humble lighthouse in the dark of night?",
    "What brings you back to Whiterun so soon?",
    "What's your business in Whiterun then?",
    "What's your business here?",
    "What business do you have out here at this hour?",
    "What are you doing here?",
    "What are you doing out so late?",
    "Why are you in here?",
    "Are you new to Falkreath or just passing through?",
    "Are you lost?",
    "Didn't expect to see you in here tonight.",
    "I wasn't expecting anyone to be out and about so late.",
};
const std::vector<std::string> kKeep = {
    "The Thieves Guild knows to keep its secrets, but it's been a while since I've had to navigate such treacherous waters.",
    "Whiterun, finally. Been too long since we got to see some proper civilization.",
    "It's been a long time since the war began.",
    "I confess, it's been some time since I last saw a storm like this brewing over Whiterun.",
    "It's been a long time since I've seen a fog as thick as this, Valbern Ironfist.",
    "It's been a while since I've been to Whiterun.",
    "It's been too long since he's had a proper meal, hasn't it Brenuin?",
    "But if you're just passing through Whiterun, I wish you luck in your quest.",
    "What business do you have with a Sunless Order hunter like me?",
    "I haven't seen you in Whiterun before.",
    "It's been a long day.",
    "You were in a bad way last time we saw each other.",
    "The last time I saw you, you were unconscious in my cave.",
    "The Jarl's been away for a while now, hasn't he?",
    "I haven't seen you around before.",
    "We've had travelers passing through, and perhaps one of them might've caught a glimpse of them.",
    "What brings such venom to your words, my friend?",
    "We will face whatever fate brings us, together.",
    "What's your business with the Nightingales?",
    "What's got you so down, Nolan?",
    "What are you doing with that sword?",
    "Can I help you?",
    "What do you want?",
    "The fog is thick this morning.",
};

constexpr int kNpc = 1;
bool removed(const std::string& text, std::map<int, int> counts = {}, const std::string& player = "Hello.",
             SentenceType type = SentenceType::Speech, std::vector<std::string> actions = {}) {
  GreetingFilterStage f(std::move(counts), player);
  std::optional<ParsedSentence> s = ParsedSentence{kNpc, text, type, std::move(actions)};
  Pending p;
  GenState st;
  f.modify(s, p, st);
  return !s.has_value();
}

ParserConfig cfg() {
  ParserConfig c;
  c.speakers = {{"Dragonborn", true}, {"Guard", false}};
  c.first_speaker = kNpc;
  c.greeting_filter = true;
  c.min_words = 1;
  return c;
}
std::vector<std::string> run(ParserConfig c, const std::vector<std::string>& chunks) {
  SentenceStream s(std::move(c));
  std::vector<std::string> out;
  for (const auto& ch : chunks) {
    for (auto& p : s.feed(ch)) out.push_back(p.text);
    if (s.stopped()) break;
  }
  for (auto& p : s.finish()) out.push_back(p.text);
  return out;
}
std::string join(const std::vector<std::string>& v) {
  std::string o;
  for (const auto& s : v) o += (o.empty() ? "" : " ") + s;
  return o;
}
const std::vector<std::string> kReply = {"Ah, Nolan. ", "It's been a while. ", "What brings you to Riften? ",
                                         "The fog is thick this morning. ", "Mind the docks."};
}  // namespace

TEST_CASE("common lines are removed from the first reply; others kept") {
  for (const auto& l : kTimeGap) {
    INFO(l);
    REQUIRE(removed(l));
  }
  for (const auto& l : kPurpose) {
    INFO(l);
    REQUIRE(removed(l));
  }
  for (const auto& l : kKeep) {
    INFO(l);
    REQUIRE_FALSE(removed(l));
  }
}

TEST_CASE("time gap removed after the first replies; purpose only in the first three") {
  for (const auto& l : kTimeGap) REQUIRE(removed(l, {{kNpc, 10}}));
  for (int earlier : {1, 2})
    for (const auto& l : kPurpose) REQUIRE(removed(l, {{kNpc, earlier}}));
  for (const auto& l : kPurpose) {
    if (l.find("so soon") != std::string::npos) continue;
    INFO(l);
    REQUIRE_FALSE(removed(l, {{kNpc, 3}}));
  }
  REQUIRE(removed("What brings you to Riften?", {{7, 3}}));  // counted per character
}

TEST_CASE("the player raising the time gap allows it, not the purpose question") {
  for (const char* p : {"How long has it been since we last met?", "I'm back.", "It\xE2\x80\x99s been a long time, old friend."})
    REQUIRE_FALSE(removed("It's been a while.", {}, p));
  REQUIRE(removed("What brings you to Riften?", {}, "How long has it been?"));
}

TEST_CASE("narrations and sentences with actions are not filtered") {
  REQUIRE_FALSE(removed("It's been a while.", {}, "Hello.", SentenceType::Narration));
  REQUIRE_FALSE(removed("What brings you to Riften?", {}, "Hello.", SentenceType::Speech, {"follow"}));
}

TEST_CASE("in the chain") {
  SECTION("untouched when disabled") {
    auto c = cfg();
    c.greeting_filter = false;
    const auto t = join(run(c, kReply));
    REQUIRE(t.find("It's been a while.") != std::string::npos);
    REQUIRE(t.find("What brings you to Riften?") != std::string::npos);
  }
  SECTION("removed lines do not count towards the sentence limit") {
    auto c = cfg();
    c.max_sentences = 3;
    REQUIRE(join(run(c, kReply)) == "Ah, Nolan. The fog is thick this morning. Mind the docks.");
  }
  SECTION("removed lines are not merged into short sentences") {
    auto c = cfg();
    c.min_words = 8;
    const auto t = join(run(c, kReply));
    REQUIRE(t.find("while") == std::string::npos);
    REQUIRE(t.find("brings") == std::string::npos);
    REQUIRE(t.find("Ah, Nolan.") != std::string::npos);
    REQUIRE(t.find("Mind the docks.") != std::string::npos);
  }
  SECTION("the character is not left silent") {
    REQUIRE(run(cfg(), {"It's been a while. ", "What brings you to Riften?"}) ==
            std::vector<std::string>{"What brings you to Riften?"});
  }
  SECTION("question removed from the third reply, kept in the fourth") {
    auto c = cfg();
    c.reply_counts = {{kNpc, 2}};
    REQUIRE(run(c, {"What brings you to Riften? ", "The fog is thick."}) == std::vector<std::string>{"The fog is thick."});
    c.reply_counts = {{kNpc, 3}};
    REQUIRE(run(c, {"What brings you to Riften?"}) == std::vector<std::string>{"What brings you to Riften?"});
  }
  SECTION("radiant conversations are not filtered") {
    auto c = cfg();
    c.speakers = {{"Guard", false}};
    c.first_speaker = 0;
    REQUIRE(run(c, {"It's been a while. ", "The fog is thick."}) ==
            std::vector<std::string>{"It's been a while.", "The fog is thick."});
  }
}
