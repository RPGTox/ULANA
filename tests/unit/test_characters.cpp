// Characters list, overrides, matching, race / gender rules, bios, hot reload (Character.unique_id,
// Character.gender).
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <tuple>

#include "core/characters/character_list.hpp"
#include "core/characters/matcher.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::characters;
using engine::CharacterFacts;

namespace {
const char* kList =
    "name,unique_id,template_id,race,gender,voice,bio,faction\n"
    "Astarion,S_Player_Astarion_c7c13742-bacd-460a-8f65-f864fe41f255,,High Elf,male,Astarion,"
    "\"{name} is a pale, sharp-tongued vampire spawn.\",Ascended\n"
    "Shadowheart,S_Player_ShadowHeart_3ed74f06-3c60-42dc-83f6-f034cb47c679,,Half-Elf,female,Shadowheart,"
    "{name} is a cleric of Shar.,\n"
    "Guard,,,Human,Radiant,,{name} guards the gate.,\n"
    "Guard,,,Dwarf,male,,{name} is a dwarven guard.,\n";

struct Rig {
  FakeFileSystem fs;
  GameProfile bg3;
  CharacterList list{fs, {}};
  Rig() {
    bg3.id = "bg3";
    bg3.id_rule.keep_after_last = "_";
    fs.seed(P("D:/r/games/bg3/characters.csv"), kList);
    list.set_sources({P("D:/r/games/bg3/characters.csv"),
                      {P("D:/r/games/bg3/character_overrides"), P("D:/r/user/games/bg3/character_overrides")}},
                     bg3.id_rule);
  }
  Character get(CharacterFacts f, bool player = false) { return resolve(f, list.rows(), bg3, player); }
};
CharacterFacts facts(std::string name, std::string id = "", std::string race = "", std::string gender = "") {
  CharacterFacts f;
  f.name = std::move(name);
  f.unique_id = std::move(id);
  f.race = std::move(race);
  f.gender = std::move(gender);
  return f;
}
}  // namespace

TEST_CASE("the list is read with its columns; extra columns are kept for {csv_*}") {
  Rig r;
  REQUIRE(r.list.rows().size() == 4);
  REQUIRE(r.list.rows()[0].voice == "Astarion");
  REQUIRE(r.list.rows()[0].extra.at("faction") == "Ascended");
  REQUIRE(r.list.names() == std::vector<std::string>{"Astarion", "Guard", "Shadowheart"});
}

TEST_CASE("matching: unique id (BG3 id rule, case-insensitive), then name + race, then name") {
  Rig r;
  auto a = r.get(facts("Someone Else", "C7C13742-BACD-460A-8F65-F864FE41F255"));
  REQUIRE(a.matched);
  REQUIRE(a.unique_id == "c7c13742-bacd-460a-8f65-f864fe41f255");
  REQUIRE(a.key == "id:c7c13742-bacd-460a-8f65-f864fe41f255");
  REQUIRE(a.bio == "Someone Else is a pale, sharp-tongued vampire spawn.");  // {name} = the in-game name
  REQUIRE(a.csv_extra.at("faction") == "Ascended");
  // Two "Guard" rows: the name alone is not enough, name + race decides.
  auto g = r.get(facts("guard", "", "Dwarf"));
  REQUIRE(g.matched);
  REQUIRE(g.bio == "guard is a dwarven guard.");
  REQUIRE_FALSE(r.get(facts("Guard")).matched);
  REQUIRE(r.get(facts("shadowheart")).matched);
}

TEST_CASE("race and gender: the list wins, the game fills unclear values; vampire kept; any gender is safe") {
  Rig r;
  auto a = r.get(facts("Astarion", "", "Wood Elf", "female"));
  REQUIRE(a.race == "High Elf");
  REQUIRE(a.gender == "male");
  auto g = r.get(facts("Guard", "", "Human", "female"));  // list gender "Radiant" = unclear
  REQUIRE(g.gender == "female");
  auto v = r.get(facts("Astarion", "", "High Elf Vampire"));
  REQUIRE(v.race == "High Elf vampire");
  REQUIRE(normalize_gender("2") == "other");
  REQUIRE(normalize_gender("Either").empty());
  REQUIRE(normalize_gender("F") == "female");
}

TEST_CASE("unknown characters get the generic bio flag with the game's race and gender") {
  Rig r;
  auto u = r.get(facts("Volo", "", "Human", "male"));
  REQUIRE_FALSE(u.matched);
  REQUIRE(u.generic_bio);
  REQUIRE(u.race == "Human");
  REQUIRE(u.gender == "male");
  REQUIRE(u.key == "name:volo");
}

TEST_CASE("players whose ids are shared are matched by name (Skyrim)") {
  Rig r;
  GameProfile sky;
  sky.player_shares_id = true;
  r.fs.seed(P("D:/r/games/bg3/characters.csv"), "name,unique_id,race,bio\nDragonborn,00000014,Nord,{name} is the Dragonborn.\n"
                                               "Lydia,00000014,Nord,{name} is a housecarl.\n");
  auto p = resolve(facts("Lydia", "00000014"), r.list.rows(), sky, true);
  REQUIRE(p.bio == "Lydia is a housecarl.");
  REQUIRE(p.key == "name:lydia");
}

TEST_CASE("overrides: user > game mod > profile; a single match is updated, else a row is added; JSON too") {
  Rig r;
  r.fs.seed(P("D:/r/games/bg3/character_overrides/profile.csv"),
            "name,unique_id,bio\nAstarion,,{name} is the profile's Astarion.\nKarlach,,{name} is a tiefling.\n");
  r.fs.seed(P("D:/r/user/games/bg3/character_overrides/mine.json"),
            R"([{"name": "Astarion", "bio": "{name} is my Astarion."}, {"name": "Minthara", "race": "Drow"}])");
  auto a = r.get(facts("Astarion"));
  REQUIRE(a.bio == "Astarion is my Astarion.");
  REQUIRE(a.race == "High Elf");  // empty override fields keep the list's
  REQUIRE(r.get(facts("Karlach")).bio == "Karlach is a tiefling.");
  auto m = r.get(facts("Minthara"));
  REQUIRE(m.matched);
  REQUIRE(m.generic_bio);  // added row without a bio
  REQUIRE(m.race == "Drow");
}

TEST_CASE("files changed on disk are read again without a restart") {
  Rig r;
  REQUIRE(r.get(facts("Shadowheart")).bio == "Shadowheart is a cleric of Shar.");
  REQUIRE_FALSE(r.list.refresh());
  r.fs.seed(P("D:/r/user/games/bg3/character_overrides/new.csv"), "name,bio\nShadowheart,{name} is a cleric of Selune.\n");
  REQUIRE(r.list.refresh());
  REQUIRE(r.get(facts("Shadowheart")).bio == "Shadowheart is a cleric of Selune.");
}

TEST_CASE("a broken override file is skipped with a warning; the rest still loads") {
  FakeFileSystem fs;
  std::vector<std::string> warnings;
  CharacterList list(fs, {}, [&](const std::string& w) { warnings.push_back(w); });
  fs.seed(P("D:/r/characters.csv"), "name,bio\nGale,{name} is a wizard.\n");
  fs.seed(P("D:/r/ov/bad.csv"), "name,bio\nX,\"never closed\n");
  list.set_sources({P("D:/r/characters.csv"), {P("D:/r/ov")}}, {});
  REQUIRE(list.rows().size() == 1);
  REQUIRE(warnings.size() == 1);
}

TEST_CASE("the shipped characters lists load and match by id") {
  for (const auto& [game, rows, who, id] : std::vector<std::tuple<std::string, std::size_t, std::string, std::string>>{
           {"bg3", 2282, "Astarion", "c7c13742-bacd-460a-8f65-f864fe41f255"},
           {"skyrim_se", 2990, "Abelone", "087750"},
           {"oblivion", 3358, "Jauffre", "01CB98"}}) {
    INFO(game);
    std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game / "characters.csv", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string error;
    auto list = rows_from_csv(ss.str(), &error);
    REQUIRE(error.empty());
    REQUIRE(list.size() == rows);
    GameProfile p;
    if (game == "bg3") p.id_rule.keep_after_last = "_";
    if (game == "oblivion") {
      p.id_rule.compare_last = 6;
      p.id_rule.partial_lengths = {5, 4, 3};
    }
    CharacterFacts f;
    f.name = "Someone";
    f.unique_id = id;
    auto c = resolve(f, list, p, false);
    REQUIRE(c.matched);
    REQUIRE(c.bio.find(who) != std::string::npos);  // the bios name the character literally
  }
}

TEST_CASE("matching order: name + ID + race ... name ... ID alone (Skyrim id rule)") {
  IdRule sky;
  sky.compare_last = 6;
  sky.partial_lengths = {5, 4, 3};
  const std::vector<CharacterRow> rows = [] {
    std::vector<CharacterRow> v(5);
    v[0].name = "Guard"; v[0].template_id = "01A2B3"; v[0].race = "Nord";
    v[1].name = "Guard"; v[1].template_id = "01A2B3"; v[1].race = "Imperial";
    v[2].name = "Guard"; v[2].template_id = "0C0FFE"; v[2].race = "Nord";
    v[3].name = "Lydia"; v[3].unique_id = "0A2C94"; v[3].template_id = "0A2C8E"; v[3].race = "Nord";
    v[4].name = "Modded"; v[4].template_id = "FE0012AB"; v[4].race = "Breton";
    return v;
  }();
  auto f = [](std::string name, std::string uid, std::string tid, std::string race) {
    CharacterFacts x;
    x.name = std::move(name);
    x.unique_id = std::move(uid);
    x.template_id = std::move(tid);
    x.race = std::move(race);
    return x;
  };
  // Name + ID is shared by two rows: the race decides. The load-order byte and "0x" do not matter.
  REQUIRE(match(rows, f("Guard", "", "0x0001A2B3", "Imperial"), sky, false) == 1u);
  // Name + ID alone is enough when it is unique, even with a race the list does not have.
  REQUIRE(match(rows, f("Guard", "", "0x000C0FFE", "Orc"), sky, false) == 2u);
  // The unique id (ref id) counts as the ID too.
  REQUIRE(match(rows, f("lydia", "0x000A2C94", "", ""), sky, false) == 3u);
  // A mod NPC with another load-order prefix: partial ID (last 5 / 4 / 3).
  REQUIRE(match(rows, f("Modded", "", "0xFE0A42AB", ""), sky, false) == 4u);
  // No ID: name + race, then name.
  REQUIRE(match(rows, f("Guard", "", "", "Imperial"), sky, false) == 1u);
  REQUIRE_FALSE(match(rows, f("Guard", "", "", "Nord"), sky, false));
  // ID alone, last: a renamed NPC.
  REQUIRE(match(rows, f("Housecarl", "", "0x000A2C8E", ""), sky, false) == 3u);
  // Players whose ids are shared: never by ID.
  REQUIRE_FALSE(match(rows, f("Housecarl", "", "0x000A2C8E", ""), sky, true));
}
