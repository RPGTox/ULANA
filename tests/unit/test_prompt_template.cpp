// Prompt template mini-language.
#include <catch2/catch_test_macros.hpp>

#include "core/prompts/template.hpp"

using namespace ulana::prompts;

TEST_CASE("variables are replaced; doubled braces are literal braces") {
  const Vars v{{"name", "Astarion"}, {"player_name", "Tav"}};
  auto r = render("You are {name}. Never speak as {player_name}. {{not a var}} and }}", v, RenderMode::Send);
  REQUIRE(r.text == "You are Astarion. Never speak as Tav. {not a var} and }");
  REQUIRE(r.unknown.empty());
}

TEST_CASE("an unknown variable is reported, kept in the preview, removed when sending") {
  const Vars v{{"name", "Gale"}};
  auto send = render("Hi {name}, {weather} today. {weather}", v, RenderMode::Send);
  REQUIRE(send.text == "Hi Gale,  today. ");
  REQUIRE(send.unknown == std::vector<std::string>{"weather"});
  auto preview = render("Hi {name}, {weather} today.", v, RenderMode::Preview);
  REQUIRE(preview.text == "Hi Gale, {weather} today.");
  REQUIRE(preview.unknown == std::vector<std::string>{"weather"});
}

TEST_CASE("a variable with a value but not allowed for the part is treated as unknown") {
  const Vars v{{"name", "Gale"}, {"trust", "a friend"}};
  const AllowedVars allowed{{"name"}};
  auto r = render("{name} is {trust}", v, RenderMode::Send, &allowed);
  REQUIRE(r.text == "Gale is ");
  REQUIRE(r.unknown == std::vector<std::string>{"trust"});
}

TEST_CASE("a prefix wildcard allows a family of variables (csv_*)") {
  const AllowedVars allowed{{"name", "csv_*"}};
  REQUIRE(allowed.allows("csv_faction"));
  REQUIRE(allowed.allows("name"));
  REQUIRE_FALSE(allowed.allows("names"));
  const Vars v{{"csv_faction", "Harpers"}};
  REQUIRE(render("Faction: {csv_faction}", v, RenderMode::Send, &allowed).text == "Faction: Harpers");
}

TEST_CASE("braces that are not a variable stay as written; UTF-8 passes through") {
  const Vars v{{"name", "Élodie"}};
  REQUIRE(render("{ name } {} {na-me} {name} — Faerûn", v, RenderMode::Send).text == "{ name } {} {na-me} Élodie — Faerûn");
  REQUIRE(render("unclosed {name", v, RenderMode::Send).text == "unclosed {name");
}

TEST_CASE("variables_in lists each variable once, in order, skipping escaped braces") {
  REQUIRE(variables_in("{a} {{b}} {c} {a} {d-e}") == std::vector<std::string>{"a", "c"});
}

TEST_CASE("a line made only of empty block variables disappears with its line break") {
  const std::vector<std::string> blocks{"contexts", "world_context"};
  const Vars empty{{"name", "Gale"}, {"contexts", ""}, {"world_context", ""}};
  REQUIRE(render("You are {name}.\n{world_context}\n{contexts}\nStay in character.", empty, RenderMode::Send, nullptr,
                 &blocks).text == "You are Gale.\nStay in character.");
  const Vars full{{"name", "Gale"}, {"contexts", "Gale:\n- Gale is tired."}, {"world_context", ""}};
  REQUIRE(render("You are {name}.\n{world_context}\n{contexts}\nEnd.", full, RenderMode::Send, nullptr, &blocks).text ==
          "You are Gale.\nGale:\n- Gale is tired.\nEnd.");
  // A line with other text, or an empty non-block variable, keeps its line.
  const Vars lore{{"lore", ""}, {"contexts", ""}};
  REQUIRE(render("A\n{lore}\nB {contexts}\nC", lore, RenderMode::Send, nullptr, &blocks).text == "A\n\nB \nC");
  // Last line dropped: no trailing line break left.
  REQUIRE(render("A\n{contexts}", lore, RenderMode::Send, nullptr, &blocks).text == "A");
}
