// Without a game mod the location stays empty; the shipped Generic main prompts
// (used by every game without its own, i.e. without a game mod) never mention a location. BG3 / Skyrim keep their
// own main prompts, so their golden prompts are unchanged (test_golden_prompts.cpp).
#include <catch2/catch_test_macros.hpp>

#include "core/prompts/prompt_builder.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace ulana::prompts;

namespace {
PromptCharacter person(std::string name, std::string race, std::string gender, bool player = false) {
  PromptCharacter p;
  p.character.name = p.character.base_name = name;
  p.character.key = "name:" + fold_name(name);
  p.character.race = std::move(race);
  p.character.gender = std::move(gender);
  p.character.generic_bio = true;
  p.is_player = player;
  return p;
}
}  // namespace

TEST_CASE("Generic one-on-one and group prompts contain no location wording") {
  test::ShippedParts sp("generic");
  TokenCounter tokens;
  PromptInput in;
  in.common = {{"game", "generic"}, {"game_name", "the game"}, {"world_name", "the Continent"}, {"language", "English"}};
  in.participants = {person("Tav", "Human", "male", true), person("Old Fisherman", "Human", "male")};
  for (bool group : {false, true}) {
    in.group = group;
    if (group) in.participants.push_back(person("Gale", "Human", "male"));
    const auto p = build_prompt(in, *sp.parts, tokens);
    const std::string& s = p.messages.at(0).content;
    INFO(s);
    REQUIRE(s.find("the world of") == std::string::npos);  // the default_location part
    REQUIRE(s.find("{location}") == std::string::npos);
    REQUIRE(s.find(" in .") == std::string::npos);
    REQUIRE(s.find("Old Fisherman") != std::string::npos);
    REQUIRE(s.find("The story takes place in the Continent.") != std::string::npos);  // {world_name}
  }
  for (const char* part : {"main_one_on_one", "main_group"}) {
    INFO(part);
    REQUIRE(sp.parts->default_text(part).find("{location}") == std::string::npos);
  }
}
