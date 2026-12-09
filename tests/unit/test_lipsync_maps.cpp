// Mouth shape map, IPA map, alignment tokenizer (LipEntry.viseme, AlignerLanguage files).
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include "core/lipsync/align_text.hpp"
#include "core/lipsync/ipa_map.hpp"
#include "core/lipsync/number_words.hpp"
#include "core/lipsync/viseme_map.hpp"

using namespace ulana::lipsync;

namespace {
std::string read_asset(const char* name) {
  std::ifstream f(std::string(ULANA_SOURCE_DIR) + "/assets/aligner/en/" + name, std::ios::binary);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
std::vector<std::string> words(const std::vector<AlignWord>& v) {
  std::vector<std::string> out;
  for (const auto& w : v) out.push_back(w.text);
  return out;
}
}  // namespace

TEST_CASE("visemes: the shipped English map; stress digits; HH takes the next phone's class", "[lipsync]") {
  auto m = VisemeMap::parse(read_asset("visemes.tsv"));
  REQUIRE(m);
  REQUIRE(m->classify("P") == "PP");
  REQUIRE(m->classify("ah0") == "aa");
  REQUIRE(m->classify("OW1") == "oh");
  REQUIRE(m->classify("HH", "EH") == "E");
  REQUIRE(m->classify("HH") == "sil");
  REQUIRE(m->classify("XX") == "sil");
  for (const char* p : {"AA", "AE", "AH", "AO", "AW", "AY", "B", "CH", "D", "DH", "EH", "ER", "EY", "F", "G", "HH", "IH",
                        "IY", "JH", "K", "L", "M", "N", "NG", "OW", "OY", "P", "R", "S", "SH", "T", "TH", "UH", "UW", "V",
                        "W", "Y", "Z", "ZH"})
    REQUIRE(m->knows(p));
}

TEST_CASE("visemes: unknown classes and lines without a tab are refused", "[lipsync]") {
  REQUIRE_FALSE(VisemeMap::parse("P\tXX\n"));
  REQUIRE_FALSE(VisemeMap::parse("P PP\n"));
  REQUIRE_FALSE(VisemeMap::parse("# only a comment\n"));
}

TEST_CASE("IPA map: longest match first, marks ignored, unmapped symbol gives nothing", "[lipsync]") {
  auto m = IpaMap::parse(read_asset("ipa_map.tsv"));
  REQUIRE(m);
  // espeak-ng en-us: "Astarion" ≈ ɐstˈɑːɹiən
  REQUIRE(m->to_model_phones("ɐstˈɑːɹiən") == std::vector<std::string>{"AH", "S", "T", "AA", "R", "IY", "AH", "N"});
  REQUIRE(m->to_model_phones("tʃˈeɪn") == std::vector<std::string>{"CH", "EY", "N"});
  REQUIRE(m->to_model_phones("fˈɔːɹti tˈuː") == std::vector<std::string>{"F", "AO", "R", "T", "IY", "T", "UW"});
  REQUIRE(m->to_model_phones("ʘ").empty());
  REQUIRE_FALSE(IpaMap::parse("a\n"));
}

TEST_CASE("tokenizer: punctuation splits, inner apostrophes stay, symbols are skipped", "[lipsync]") {
  REQUIRE(words(tokenize_for_alignment("Hello, Astarion! Don't go - it's 42.")) ==
          std::vector<std::string>{"Hello", "Astarion", "Don't", "go", "it's", "42"});
  REQUIRE(words(tokenize_for_alignment("\xE2\x80\x9CYou\xE2\x80\x99re late\xE2\x80\xA6\xE2\x80\x9D")) ==
          std::vector<std::string>{"You're", "late"});
  REQUIRE(words(tokenize_for_alignment("'Tis the north-east... ?! *")) == std::vector<std::string>{"Tis", "the", "north", "east"});
  REQUIRE(tokenize_for_alignment("Ulfric")[0].lookup == "ulfric");
  REQUIRE(tokenize_for_alignment("Zoë")[0].text == "Zoë");
  REQUIRE(tokenize_for_alignment("... !").empty());
}

TEST_CASE("English number readings: cardinal, with and, year, digit by digit", "[lipsync]") {
  using V = std::vector<std::string>;
  REQUIRE(english_number_readings("1492") == V{"one thousand four hundred ninety two", "one thousand four hundred and ninety two",
                                               "fourteen ninety two", "one four nine two"});
  REQUIRE(english_number_readings("1905")[2] == "nineteen oh five");
  REQUIRE(english_number_readings("2000") == V{"two thousand", "two zero zero zero"});
  REQUIRE(english_number_readings("42") == V{"forty two", "four two"});
  REQUIRE(english_number_readings("7") == V{"seven"});
  REQUIRE(english_number_readings("0") == V{"zero"});
  REQUIRE(english_number_readings("007") == V{"zero zero seven"});
  REQUIRE(english_number_readings("1000005")[1] == "one million and five");
  REQUIRE(english_number_readings("12a").empty());
  REQUIRE(english_number_readings("1234567890").empty());
}
