// TextSplitter (VoiceLine.text, edge cases of the text to speak).
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/tts/text_splitter.hpp"

using namespace ulana;

TEST_CASE("nothing to say is skipped") {
  REQUIRE(split_for_speech("", 300).empty());
  REQUIRE(split_for_speech("   ", 300).empty());
  REQUIRE(split_for_speech("...!?", 300).empty());
  REQUIRE(split_for_speech("\xF0\x9F\x98\x80\xF0\x9F\x91\x8D", 300).empty());  // emoji only
  REQUIRE(split_for_speech("\xE2\x80\xA6", 300).empty());                       // ellipsis only
  REQUIRE(is_speakable("\xC3\x89t\xC3\xA9"));                                   // accented letters
  REQUIRE(is_speakable("\xE4\xBD\xA0\xE5\xA5\xBD"));                            // CJK ideographs
  REQUIRE(is_speakable("42"));
}

TEST_CASE("short text is one piece, trimmed") {
  const auto parts = split_for_speech("  Hello there, traveller.  ", 300);
  REQUIRE(parts == std::vector<std::string>{"Hello there, traveller."});
}

TEST_CASE("long text is cut at sentence ends and sentences are packed") {
  const std::string s1 = "The road to the north is long.";
  const std::string s2 = "Wolves hunt there at night!";
  const std::string s3 = "Are you sure you want to go?";
  const auto parts = split_for_speech(s1 + " " + s2 + " " + s3, 60);
  REQUIRE(parts == std::vector<std::string>{s1 + " " + s2, s3});
  for (const auto& p : parts) REQUIRE(p.size() <= 60);
}

TEST_CASE("decimal points and initials inside words do not cut") {
  const auto parts = split_for_speech("It costs 3.5 gold. Ask J.R. at the inn about it later today.", 30);
  REQUIRE(parts.front().rfind("It costs 3.5 gold.", 0) == 0);  // "3.5" is not a sentence end
  for (const auto& p : parts) REQUIRE(p.size() <= 30);
}

TEST_CASE("CJK sentence ends cut without spaces") {
  const std::string a = "\xE4\xBD\xA0\xE5\xA5\xBD\xE3\x80\x82";            // 你好。
  const std::string b = "\xE6\x88\x91\xE5\xBE\x88\xE5\xA5\xBD\xEF\xBC\x81";  // 我很好！
  const auto parts = split_for_speech(a + b, 12);
  REQUIRE(parts == std::vector<std::string>{a, b});
}

TEST_CASE("a sentence longer than the limit is cut at commas, then spaces, then hard") {
  const std::string clause1 = "When the moon rises over the old tower";
  const std::string clause2 = "the gates open for those who know the word";
  auto parts = split_for_speech(clause1 + ", " + clause2 + ".", 50);
  REQUIRE(parts.size() == 2);
  REQUIRE(parts[0] == clause1 + ",");
  REQUIRE(parts[1] == clause2 + ".");

  parts = split_for_speech("one two three four five six seven eight nine ten eleven twelve", 20);
  for (const auto& p : parts) REQUIRE(p.size() <= 20);
  REQUIRE(parts.front() == "one two three four");

  const std::string word(50, 'a');
  parts = split_for_speech(word, 20);
  REQUIRE(parts.size() == 3);
  REQUIRE(parts[0].size() == 20);
}

TEST_CASE("hard cuts never split a UTF-8 character") {
  std::string accented;
  for (int i = 0; i < 30; ++i) accented += "\xC3\xA9";  // 60 bytes of 'é'
  const auto parts = split_for_speech(accented, 25);
  for (const auto& p : parts) {
    REQUIRE(p.size() <= 25);
    REQUIRE(p.size() % 2 == 0);
  }
}
