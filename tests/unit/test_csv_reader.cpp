// CSV reader.
#include <catch2/catch_test_macros.hpp>

#include "core/characters/csv_reader.hpp"

using namespace ulana::characters;

TEST_CASE("header, rows, quoted fields with commas, doubled quotes and line breaks") {
  const char* text =
      "name,race,bio\n"
      "Astarion,High Elf,\"{name} is a vampire spawn, charming and \"\"dangerous\"\".\nHe hates the sun.\"\n"
      "Gale,Human,Gale is a wizard.\n";
  auto t = parse_csv(text);
  REQUIRE(t);
  REQUIRE(t->header == std::vector<std::string>{"name", "race", "bio"});
  REQUIRE(t->rows.size() == 2);
  REQUIRE(t->rows[0][2] == "{name} is a vampire spawn, charming and \"dangerous\".\nHe hates the sun.");
  REQUIRE(t->rows[1][0] == "Gale");
}

TEST_CASE("BOM, CRLF, blank lines, missing trailing fields, no final line break") {
  auto t = parse_csv("\xEF\xBB\xBFname,race,bio\r\nLydia,Nord\r\n\r\n\"Multi\r\nline\",x,y");
  REQUIRE(t);
  REQUIRE(t->header[0] == "name");
  REQUIRE(t->rows.size() == 2);
  REQUIRE(t->rows[0] == std::vector<std::string>{"Lydia", "Nord", ""});
  REQUIRE(t->rows[1][0] == "Multi\nline");
}

TEST_CASE("columns are found case-insensitively and trimmed") {
  auto t = parse_csv("Name , Unique_ID,bio\n");
  REQUIRE(t);
  REQUIRE(t->column("name") == 0);
  REQUIRE(t->column("unique_id") == 1);
  REQUIRE_FALSE(t->column("voice_model"));
}

TEST_CASE("an unclosed quote is an error with its line") {
  auto t = parse_csv("name,bio\nA,ok\nB,\"never closed\n");
  REQUIRE_FALSE(t);
  REQUIRE(t.error().line == 3);
}

TEST_CASE("write_csv quotes when needed and reads back the same") {
  CsvTable t;
  t.header = {"name", "bio"};
  t.rows = {{"Shadowheart", "She says \"no\", often.\nThen leaves."}, {"Karlach", "plain"}};
  auto back = parse_csv(write_csv(t));
  REQUIRE(back);
  REQUIRE(back->rows == t.rows);
}

TEST_CASE("empty text: empty table") {
  auto t = parse_csv("");
  REQUIRE(t);
  REQUIRE(t->header.empty());
  REQUIRE(t->rows.empty());
}

// Rows written back for an export.
#include "core/characters/character_list.hpp"

TEST_CASE("rows_to_csv: profile columns first, then used known columns, then extras; quoting; round trip", "[profiles]") {
  using namespace ulana::characters;
  const std::string src =
      "name,race,gender,bio,advanced_voice_model\n"
      "Astarion,High Elf,Male,\"Pale, red-eyed; says \"\"darling\"\"\nand smiles\",AstarionHQ\n"
      "Lae'zel,Githyanki,Female,A warrior,\n";
  auto rows = rows_from_csv(src);
  REQUIRE(rows.size() == 2);
  CharacterRow mine;
  mine.name = "Toto";
  mine.voice = "MyVoice";
  mine.extra["mood"] = "grumpy";
  rows.push_back(mine);
  const std::string out = rows_to_csv(rows, csv_column_keys(src));
  REQUIRE(out.starts_with("name,race,gender,bio,advanced_voice_model,voice,mood\n"));
  REQUIRE(out.find('\r') == std::string::npos);
  REQUIRE_FALSE(out.starts_with("\xEF\xBB\xBF"));
  REQUIRE(out.find("\"Pale, red-eyed; says \"\"darling\"\"\nand smiles\"") != std::string::npos);
  const auto back = rows_from_csv(out);
  REQUIRE(back.size() == 3);
  REQUIRE(back[0].bio == rows[0].bio);
  REQUIRE(back[0].extra.at("advanced_voice_model") == "AstarionHQ");
  REQUIRE(back[2].name == "Toto");
  REQUIRE(back[2].voice == "MyVoice");
  REQUIRE(back[2].extra.at("mood") == "grumpy");
  REQUIRE(rows_to_csv(back, csv_column_keys(out)) == out);
}
