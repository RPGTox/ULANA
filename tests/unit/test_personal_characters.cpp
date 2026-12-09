// manual.csv with the override columns, one row
// per name, atomic writes, damaged file quarantined, read back by the characters list as a user override.
#include <catch2/catch_test_macros.hpp>

#include "core/characters/character_list.hpp"
#include "core/characters/csv_reader.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/manual/personal_characters.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::manual;

namespace {
const auto kFile = [] { return P("D:/r/user/games/generic/character_overrides/manual.csv"); };
}

TEST_CASE("a personal character is saved with the override columns and read back by the characters list") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  auto r = save_personal_character(fs, clock, kFile(), {"Old Fisherman", "Human", "male", "MaleOld"});
  REQUIRE(r.ok);
  REQUIRE(r.message.empty());
  auto table = characters::parse_csv(fs.read_text(kFile()).value()).value();
  REQUIRE(table.header == std::vector<std::string>{"name", "race", "gender", "voice"});
  REQUIRE(table.rows.size() == 1);
  REQUIRE(table.rows[0][0] == "Old Fisherman");
  REQUIRE(table.rows[0][3] == "MaleOld");

  characters::CharacterList list(fs, IdRule{});
  list.set_sources({P("D:/r/games/generic/characters.csv"), {P("D:/r/user/games/generic/character_overrides")}}, IdRule{});
  const auto& rows = list.rows();
  REQUIRE(rows.size() == 1);
  REQUIRE(rows[0].name == "Old Fisherman");
  REQUIRE(rows[0].race == "Human");
  REQUIRE(rows[0].voice == "MaleOld");
}

TEST_CASE("saving the same name again replaces its row (case-insensitive); other rows and columns are kept") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  fs.seed(kFile(), "name,race,bio\nInnkeeper,Dwarf,Runs the inn.\nold fisherman,Elf,\n");
  REQUIRE(save_personal_character(fs, clock, kFile(), {"Old Fisherman", "Human", "male", "MaleOld"}).ok);
  auto table = characters::parse_csv(fs.read_text(kFile()).value()).value();
  REQUIRE(table.rows.size() == 2);
  REQUIRE(table.rows[0][*table.column("bio")] == "Runs the inn.");
  REQUIRE(table.rows[1][*table.column("name")] == "Old Fisherman");
  REQUIRE(table.rows[1][*table.column("race")] == "Human");
  REQUIRE(table.rows[1][*table.column("voice")] == "MaleOld");
}

TEST_CASE("a damaged file is quarantined, never overwritten; forbidden names are refused") {
  FakeFileSystem fs;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  FakeClock clock;
  fs.seed(kFile(), "name,race\n\"unclosed,Human\n");
  auto r = save_personal_character(fs, clock, kFile(), {"Stranger", "", "", ""});
  REQUIRE(r.ok);
  REQUIRE(r.message.find("damaged") != std::string::npos);
  bool quarantined = false;
  for (const auto& f : fs.files())
    if (to_utf8(f.filename()).find("manual.corrupt-") == 0) quarantined = true;
  REQUIRE(quarantined);
  REQUIRE(characters::parse_csv(fs.read_text(kFile()).value()).value().rows.size() == 1);

  auto bad = save_personal_character(fs, clock, kFile(), {"a/b", "", "", ""});
  REQUIRE_FALSE(bad.ok);
  REQUIRE_FALSE(bad.message.empty());
}
