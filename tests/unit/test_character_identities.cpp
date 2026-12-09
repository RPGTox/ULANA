// Character identities: readable
// races, identities for everyone incl. the player, the default prompts use {character_identities},
// summaries name the player, a single NPC's bio is not prefixed, {name} in override bios, and
// one-on-one replies keep their speaker prefix.
#include <catch2/catch_test_macros.hpp>

#include "core/characters/matcher.hpp"
#include "core/memory/summarizer.hpp"
#include "core/prompts/prompt_builder.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace ulana::prompts;

namespace {
PromptCharacter person(std::string name, std::string race, std::string gender, bool is_player = false) {
  PromptCharacter p;
  p.character.name = name;
  p.character.base_name = name;
  p.character.key = "name:" + name;
  p.character.race = std::move(race);
  p.character.gender = std::move(gender);
  p.character.bio = name + " has a bio.";
  p.is_player = is_player;
  return p;
}
}  // namespace

TEST_CASE("readable race of the game's race records") {
  using characters::readable_race;
  REQUIRE(readable_race("[Race <NordRace (00013746)>]") == "Nord");
  REQUIRE(readable_race("[Race <DarkElfRace (00013742)>]") == "Dark Elf");
  REQUIRE(readable_race("[Race <NordRaceVampire (00088794)>]") == "Nord vampire");
  REQUIRE(readable_race("[Race <SuperMutantRace (0001A009)>]") == "Super Mutant");
  REQUIRE(readable_race("Khajiit") == "Khajiit");
  REQUIRE(readable_race("Unknown Race") == "");
  REQUIRE(readable_race("") == "");
}

TEST_CASE("identities: NPC, player, and everyone joined in order") {
  test::ShippedParts sp("skyrim_se");
  REQUIRE(character_identities({person("Guard", "Imperial", "male")}, *sp.parts) == "Guard is a male Imperial.");
  REQUIRE(character_identities({person("Dragonborn", "Nord", "male", true)}, *sp.parts) == "Dragonborn is a male Nord.");
  REQUIRE(character_identities({person("Guard", "Imperial", "female"), person("Dragonborn", "Nord", "male", true)},
                               *sp.parts) == "Guard is a female Imperial. Dragonborn is a male Nord.");
}

TEST_CASE("every shipped main, summary and condensing prompt uses {character_identities} with allowed variables only") {
  for (const char* game : {"generic", "bg3", "skyrim_se"}) {
    INFO(game);
    test::ShippedParts sp(game);
    for (const char* id : {"main_one_on_one", "main_group", "summary", "condense"}) {
      INFO(id);
      const std::string text = sp.parts->text(id);
      REQUIRE(text.find("{character_identities}") != std::string::npos);
      const auto allowed = allowed_variables(id);
      for (const auto& v : variables_in(text)) {
        INFO(v);
        REQUIRE(allowed.allows(v));
      }
    }
  }
}

TEST_CASE("a summary refers to the player by name") {
  REQUIRE(memory::clean_summary("The user greeted Lydia. Lydia thanked the user.", "Lydia", "Dragonborn") ==
          "Dragonborn greeted Lydia. Lydia thanked Dragonborn.");
}

TEST_CASE("a single NPC's bio is not prefixed with its name") {
  test::ShippedParts sp("skyrim_se");
  sp.set("main_one_on_one", "{bio}");
  PromptInput in;
  auto guard = person("Guard", "Imperial", "male");
  guard.character.bio = "You are a male Imperial Guard.";
  in.participants = {guard, person("Astrid", "Nord", "female", true)};
  const auto out = build_prompt(in, *sp.parts, TokenCounter{});
  REQUIRE(out.messages[0].content == "You are a male Imperial Guard.");
}

TEST_CASE("the Skyrim prompts remind who the NPCs are") {
  test::ShippedParts sp("skyrim_se");
  REQUIRE(sp.parts->text("main_one_on_one").find("you are {name}, and only {name}. {player_name} is someone else") !=
          std::string::npos);
  REQUIRE(sp.parts->text("main_group").find("{player_name} is someone else") != std::string::npos);
}

TEST_CASE("{name} in an override bio is replaced by the character's name") {
  characters::CharacterRow row;
  row.name = "Guard";
  row.race = "Imperial";
  row.gender = "Male";
  row.bio = "{name} is a guard of Whiterun. {name} is loyal to Jarl Balgruuf.";
  engine::CharacterFacts f;
  f.name = "Guard";
  f.race = "[Race <ImperialRace (00013744)>]";
  GameProfile profile;
  const auto c = characters::resolve(f, {row}, profile, false);
  REQUIRE(c.bio == "Guard is a guard of Whiterun. Guard is loyal to Jarl Balgruuf.");
  REQUIRE(c.race == "Imperial");
  REQUIRE(c.gender == "male");
}

TEST_CASE("a one-on-one reply names its speaker") {
  test::ShippedParts sp("skyrim_se");
  PromptInput in;
  in.participants = {person("Guard", "Imperial", "male"), person("Prisoner", "Nord", "male", true)};
  in.history = {{{}, {{"name:Guard", "Guard", "Who goes there?"}}}};
  const auto out = build_prompt(in, *sp.parts, TokenCounter{});
  REQUIRE(out.messages.back().role == "assistant");
  REQUIRE(out.messages.back().content == "Guard: Who goes there?");
}
