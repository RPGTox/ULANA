// Parser chain: whole replies, then one section per stage.
#include <catch2/catch_test_macros.hpp>

#include "core/llm/sentence_stream.hpp"

using namespace ulana::llm;

namespace {
// Player "Dragonborn", NPC "Guard".
ParserConfig pc_to_npc() {
  ParserConfig c;
  c.speakers = {{"Dragonborn", true}, {"Guard", false}};
  c.first_speaker = 1;
  c.actions = {{"Wave", "wave"}};
  return c;
}
struct Out {
  std::vector<std::string> texts;
  std::vector<SentenceType> types;
  std::vector<ParsedSentence> all;
};
Out run(ParserConfig c, const std::vector<std::string>& chunks) {
  SentenceStream s(std::move(c));
  Out o;
  auto take = [&](std::vector<ParsedSentence> v) {
    for (auto& p : v) {
      o.texts.push_back(p.text);
      o.types.push_back(p.type);
      o.all.push_back(p);
    }
  };
  for (const auto& ch : chunks) {
    take(s.feed(ch));
    if (s.stopped()) break;
  }
  take(s.finish());
  return o;
}
constexpr auto S = SentenceType::Speech;
constexpr auto N = SentenceType::Narration;
}  // namespace

TEST_CASE("whole replies through the parser chain") {
  SECTION("basic speech") {
    auto o = run(pc_to_npc(), {"Hello ", "world."});
    REQUIRE(o.texts == std::vector<std::string>{"Hello world."});
  }
  SECTION("narration kept (narrator)") {
    auto c = pc_to_npc();
    c.narration = NarrationHandling::Narrator;
    auto o = run(c, {"(The ", "guard ", "sighs.) ", "Okay, ", "move ", "along."});
    REQUIRE(o.texts == std::vector<std::string>{"The guard sighs.", "Okay, move along."});
    REQUIRE(o.types == std::vector{N, S});
  }
  SECTION("narration cut") {
    auto o = run(pc_to_npc(), {"(The ", "guard ", "sighs.) ", "Okay, ", "move ", "along."});
    REQUIRE(o.texts == std::vector<std::string>{"Okay, move along."});
  }
  SECTION("speech mixed with narration") {
    auto c = pc_to_npc();
    c.narration = NarrationHandling::Narrator;
    auto o = run(c, {"Hello ", "there. ", "(He ", "nods.) ", "Need ", "something?"});
    REQUIRE(o.texts == std::vector<std::string>{"Hello there.", "He nods.", "Need something?"});
    REQUIRE(o.types == std::vector{S, N, S});
  }
  SECTION("partial words + limit to 1 sentence") {
    auto c = pc_to_npc();
    c.max_sentences = 1;
    c.min_words = 1;
    auto o = run(c, {"Parti", "al ", "sent", "ence.", " Next."});
    REQUIRE(o.texts == std::vector<std::string>{"Partial sentence."});
  }
  SECTION("short sentences merged") {
    auto c = pc_to_npc();
    c.min_words = 2;
    REQUIRE(run(c, {"Hi.", " Yo."}).texts == std::vector<std::string>{"Hi. Yo."});
  }
  SECTION("non-western punctuation (CJK: one word, full-width ! is not a cut)") {
    REQUIRE(run(pc_to_npc(), {"你好！", "再见。"}).texts == std::vector<std::string>{"你好！再见。"});
  }
  SECTION("character change prefix removed") {
    REQUIRE(run(pc_to_npc(), {"Guard: ", "Watch ", "out!"}).texts == std::vector<std::string>{"Watch out!"});
  }
  SECTION("action keyword") {
    auto o = run(pc_to_npc(), {"Wave: ", "See ", "you ", "later."});
    REQUIRE(o.texts == std::vector<std::string>{"See you later."});
    REQUIRE(o.all[0].actions == std::vector<std::string>{"wave"});
  }
  SECTION("limit: two sentences") {
    auto c = pc_to_npc();
    c.max_sentences = 2;
    c.min_words = 1;
    REQUIRE(run(c, {"One.", " Two.", " Three."}).texts == std::vector<std::string>{"One.", "Two."});
  }
  SECTION("'As a XYZ,' removed") {
    auto c = pc_to_npc();
    c.min_words = 1;
    REQUIRE(run(c, {"As a hunter, I hunt.", " Thanks."}).texts == std::vector<std::string>{"I hunt.", "Thanks."});
  }
  SECTION("whole sentences as tokens") {
    auto c = pc_to_npc();
    c.min_words = 1;
    auto o = run(c, {"Lorem ipsum dolor sit amet, consectetur adipiscing elit. ", "Ut enim ad minim veniam, quis nostrud. ",
                     "Duis aute irure dolor."});
    REQUIRE(o.texts == std::vector<std::string>{"Lorem ipsum dolor sit amet, consectetur adipiscing elit.",
                                                "Ut enim ad minim veniam, quis nostrud.", "Duis aute irure dolor."});
  }
}

TEST_CASE("change character stage") {
  ParserConfig c;
  c.speakers = {{"Dragonborn", true}, {"Svana Far-Shield", false}, {"Lydia", false}};
  c.first_speaker = 2;
  c.min_words = 1;
  SECTION("prefix switches the speaker; first word of a long name works; case-insensitive") {
    auto o = run(c, {"svana: Hello there. Lydia: Hi."});
    REQUIRE(o.texts == std::vector<std::string>{"Hello there.", "Hi."});
    REQUIRE(o.all[0].speaker == 1);
    REQUIRE(o.all[1].speaker == 2);
  }
  SECTION("text before the name is said by the current speaker first") {
    auto o = run(c, {"Well then Svana Far-Shield: Go."});
    REQUIRE(o.texts == std::vector<std::string>{"Well then", "Go."});
    REQUIRE(o.all[0].speaker == 2);
    REQUIRE(o.all[1].speaker == 1);
  }
  SECTION("the model writing the player's line stops the reply (name or 'Player:')") {
    SentenceStream s(c);
    auto a = s.feed("Fine. Dragonborn: I agree. More.");
    REQUIRE(s.stopped());
    REQUIRE(s.stopped_on_player());
    auto b = s.finish();
    REQUIRE(a.size() + b.size() == 1);
    SentenceStream p(c);
    p.feed("Sure. Player: ok.");
    REQUIRE(p.stopped_on_player());
  }
  SECTION("a colon that is not a name ends a sentence") {
    REQUIRE(run(c, {"Listen: the road is closed."}).texts == std::vector<std::string>{"Listen:", "the road is closed."});
  }
}

TEST_CASE("narration stage state machine") {
  ParserConfig c = pc_to_npc();
  c.narration = NarrationHandling::Speaker;
  c.min_words = 1;
  SECTION("asterisks open and close; speech after") {
    auto o = run(c, {"*smiles warmly* Welcome back."});
    REQUIRE(o.texts == std::vector<std::string>{"smiles warmly", "Welcome back."});
    REQUIRE(o.types == std::vector{N, S});
  }
  SECTION("quoted speech inside narration") {
    auto o = run(c, {"He waves. \"Over here!\" he shouts."});
    REQUIRE(o.types.size() == 3);
    REQUIRE(o.texts[1] == "Over here!");
    REQUIRE(o.types[1] == S);
  }
  SECTION("off: brackets are spoken (only [ and { replaced)") {
    c.narration = NarrationHandling::Off;
    REQUIRE(run(c, {"[sighs] Fine."}).texts == std::vector<std::string>{"(sighs) Fine."});
  }
}

TEST_CASE("sentence end and length merge") {
  ParserConfig c = pc_to_npc();
  SECTION("runs of end marks stay together, even split across chunks (fix)") {
    c.min_words = 1;
    REQUIRE(run(c, {"Really?", "! Yes."}).texts == std::vector<std::string>{"Really?!", "Yes."});
  }
  SECTION("text without final punctuation at the end is dropped") {
    c.min_words = 1;
    REQUIRE(run(c, {"Hello there. And then"}).texts == std::vector<std::string>{"Hello there."});
  }
  SECTION("merging continues until N words; a long sentence after a short one of another type waits") {
    auto o = run(c, {"Hi. Yes. Of course I will."});
    REQUIRE(o.texts == std::vector<std::string>{"Hi. Yes. Of course I will."});
    REQUIRE(run(c, {"A b c. D e f."}).texts == std::vector<std::string>{"A b c.", "D e f."});
  }
  SECTION("count_words: Python split()") {
    REQUIRE(count_words("  a  b\tc\n") == 3);
    REQUIRE(count_words("你好！再见。") == 1);
    REQUIRE(count_words("") == 0);
  }
}

TEST_CASE("cleaning on the whole reply (fix: split across chunks)") {
  ParserConfig c = pc_to_npc();
  c.narration = NarrationHandling::Speaker;
  c.min_words = 1;
  auto o = run(c, {"*", "*grins** Well, ", "well, well. Line\none."});
  REQUIRE(o.texts == std::vector<std::string>{"grins", "Well well well.", "Line one."});
  REQUIRE(clean_text("{a} [b]", U".") == "(a) (b)");
}

TEST_CASE("actions only for the given keywords, case-sensitive") {
  ParserConfig c = pc_to_npc();
  c.min_words = 1;
  REQUIRE(run(c, {"wave: Hi there."}).all[0].actions.empty());
  c.actions.clear();
  REQUIRE(run(c, {"Wave: Hi there."}).all[0].actions.empty());
}

TEST_CASE("radiant (no player): no sentence limit") {
  ParserConfig c;
  c.speakers = {{"Guard", false}, {"Lydia", false}};
  c.max_sentences = 1;
  c.min_words = 1;
  REQUIRE(run(c, {"One. Two. Three."}).texts.size() == 3);
}

TEST_CASE("cancel releases what is in progress, without the greeting keep line") {
  SentenceStream s(pc_to_npc());
  REQUIRE(s.feed("Hi. ").empty());  // short: held for merging
  auto out = s.finish(true);
  REQUIRE(out.size() == 1);
  REQUIRE(out[0].text == "Hi.");
}
