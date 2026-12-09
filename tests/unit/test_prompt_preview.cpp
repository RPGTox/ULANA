// Logic of the Prompts tab: grouped parts, unknown
// variables, the sample-conversation preview, unsaved edits shown in the preview only.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>

#include "core/app/prompt_preview.hpp"
#include "core/characters/character_list.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;

namespace {
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
engine::Action follow() {
  engine::Action a;
  a.identifier = "follow";
  a.name = "Follow";
  a.key = "Follow";
  a.description = "The character follows the player.";
  a.prompt = "- {key}: {name} agrees to follow {player_name}.";
  return a;
}
PreviewInput sample_input() {
  PreviewInput in;
  in.player_name = "Arin";
  in.common = {{"game", "generic"}, {"game_name", "the game"}, {"world_name", "the world of the game"}, {"language", "English"}};
  in.actions = {follow()};
  return in;
}
}  // namespace

TEST_CASE("every catalog part is listed once, in its group, then one part per action") {
  const auto groups = prompt_part_groups({follow()});
  std::set<std::string> seen;
  for (const auto& g : groups)
    for (const auto& id : g.ids) REQUIRE(seen.insert(id).second);
  REQUIRE(seen.size() == prompts::part_catalog().size() + 1);
  const auto actions = std::find_if(groups.begin(), groups.end(), [](const PartGroup& g) { return g.name == "Actions"; });
  REQUIRE(actions != groups.end());
  REQUIRE(actions->ids.back() == "action_follow");  // after the catalog's own action parts
  REQUIRE(has(part_description("action_follow", {follow()}), "keyword Follow"));
  REQUIRE_FALSE(part_description("main_one_on_one", {}).empty());
}

TEST_CASE("unknown variables of a part are listed") {
  REQUIRE(unknown_variables("main_one_on_one", "{name} {foo} {csv_notes} {{literal}}") == std::vector<std::string>{"foo"});
  REQUIRE(unknown_variables("action_follow", "{key} {name} {player_name} {names}") == std::vector<std::string>{"names"});
  REQUIRE(unknown_variables("switch_reminder", "{new_player} {speakers}").empty());
}

TEST_CASE("preview: a whole one-on-one prompt from sample data, the profile's characters first") {
  test::ShippedParts sp("generic");
  sp.parts->set_runtime_defaults({{"action_follow", follow().prompt}});
  prompts::TokenCounter tokens;
  auto in = sample_input();
  in.rows = characters::rows_from_csv("name,race,gender,bio\nLydia,Nord,female,Lydia is a housecarl.\nFarengar,Breton,male,A wizard.\n");
  const std::string t = preview_text(build_preview(*sp.parts, tokens, in, false));
  INFO(t);
  REQUIRE(t.starts_with("### system\n"));
  REQUIRE(has(t, "Lydia is a housecarl."));
  REQUIRE_FALSE(has(t, "A wizard."));  // one character in one-on-one
  REQUIRE(has(t, "Lydia remembers:"));
  REQUIRE(has(t, "- Lydia is resting by the fire."));
  REQUIRE(has(t, "- It is a calm evening."));
  REQUIRE(has(t, "- Follow: Lydia agrees to follow Arin."));
  REQUIRE(has(t, "### user\nArin: Hello. How are you today?"));
  REQUIRE(has(t, "### assistant\nLydia: Well enough, thank you."));
}

TEST_CASE("preview: a group uses two characters; no list gives neutral sample characters") {
  test::ShippedParts sp("generic");
  prompts::TokenCounter tokens;
  const std::string t = preview_text(build_preview(*sp.parts, tokens, sample_input(), true));
  INFO(t);
  REQUIRE(has(t, "Mara"));
  REQUIRE(has(t, "Doran"));
  REQUIRE(has(t, "Mara is a female elf."));
}

TEST_CASE("an unsaved edit shows in the preview only; saving makes it the part, reset brings the default back") {
  test::ShippedParts sp("generic");
  prompts::TokenCounter tokens;
  const std::string shipped = sp.parts->text("world_context_header");
  sp.parts->set_override("world_context_header", "AROUND {unknown_thing}:");
  REQUIRE(sp.parts->source("world_context_header") != prompts::PartSource::User);  // not edited yet
  REQUIRE(sp.parts->default_text("world_context_header") == shipped);
  const std::string t = preview_text(build_preview(*sp.parts, tokens, sample_input(), false));
  REQUIRE(has(t, "AROUND {unknown_thing}:"));  // Preview mode keeps unknown variables visible
  sp.parts->set_override("world_context_header", std::nullopt);
  REQUIRE(sp.parts->text("world_context_header") == shipped);
  REQUIRE(sp.parts->write_user("world_context_header", "Around you:"));
  REQUIRE(sp.parts->source("world_context_header") == prompts::PartSource::User);
  REQUIRE(sp.parts->text("world_context_header") == "Around you:");
  REQUIRE(sp.parts->reset_to_default("world_context_header"));
  REQUIRE(sp.parts->text("world_context_header") == shipped);
}

// The Prompts tab previews the part being edited, with sample values (actions included).
TEST_CASE("preview_part: the edited part alone, its variables filled from a sample conversation", "[prompts]") {
  test::ShippedParts sp("generic");
  sp.parts->set_runtime_defaults({{"action_follow", follow().prompt}});
  prompts::TokenCounter tokens;
  auto in = sample_input();
  in.rows = characters::rows_from_csv("name,race,gender,bio\nLydia,Nord,female,Lydia is a housecarl.\nFarengar,Breton,male,A wizard.\n");

  // The main prompt: only the system text (no "### user" sample exchange), with the bio of the sample character.
  auto main = preview_part(*sp.parts, tokens, in, "main_one_on_one");
  REQUIRE(main);
  REQUIRE(has(*main, "Lydia is a housecarl."));
  REQUIRE_FALSE(has(*main, "### "));
  REQUIRE_FALSE(has(*main, "Shall we go on?"));
  // Group parts use a group sample: both characters.
  auto group = preview_part(*sp.parts, tokens, in, "main_group");
  REQUIRE(has(*group, "Lydia"));
  REQUIRE(has(*group, "Farengar"));

  // An unsaved edit is what the preview shows; unknown variables stay visible.
  sp.parts->set_override("event_joins", std::string("{name} joins ({reason}) in {world_name}. {foo}"));
  auto ev = preview_part(*sp.parts, tokens, in, "event_joins");
  REQUIRE(*ev == "Lydia joins (they were called away) in the world of the game. {foo}");
  sp.parts->set_override("identity_line", std::string("{name}: {gender_word} {race}"));
  REQUIRE(*preview_part(*sp.parts, tokens, in, "identity_line") == "Lydia: female Nord");

  // Action prompts have a preview too, {key} being the action's keyword.
  auto act = preview_part(*sp.parts, tokens, in, "action_follow");
  REQUIRE(act);
  REQUIRE(*act == "- Follow: Lydia agrees to follow Arin.");
  REQUIRE(preview_part(*sp.parts, tokens, in, "actions_header"));
  REQUIRE(preview_part(*sp.parts, tokens, in, "actions_join"));
}

// actions_footer closes the action list once; actions_join stays the separator.
TEST_CASE("the action list ends with actions_footer, once", "[prompts]") {
  test::ShippedParts sp("generic");
  engine::Action stay = follow();
  stay.identifier = "stay";
  stay.key = "Stay";
  stay.prompt = "- {key}: {name} stays here.";
  sp.parts->set_runtime_defaults({{"action_follow", follow().prompt}, {"action_stay", stay.prompt}});
  prompts::TokenCounter tokens;
  auto in = sample_input();
  in.actions = {follow(), stay};
  const std::string t = preview_text(build_preview(*sp.parts, tokens, in, false));
  const std::string footer = std::string(trim(sp.parts->text("actions_footer")));
  REQUIRE_FALSE(footer.empty());
  const auto at = t.find(footer);
  REQUIRE(at != std::string::npos);
  REQUIRE(t.find(footer, at + 1) == std::string::npos);                // once
  REQUIRE(t.find("- Stay: Mara stays here.\n" + footer) != std::string::npos);  // right after the last action
  in.actions.clear();
  REQUIRE_FALSE(has(preview_text(build_preview(*sp.parts, tokens, in, false)), footer));  // no action: no footer
}
