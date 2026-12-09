// Prompts tab support: the parts grouped for the list,
// unknown variables of a text, and a whole prompt built from a sample conversation (one-on-one or
// group) with the profile's own characters, in Preview mode (unknown variables stay visible).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/characters/character.hpp"
#include "core/engine/actions.hpp"
#include "core/games/profile.hpp"
#include "core/prompts/prompt_builder.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "core/prompts/token_estimate.hpp"

namespace ulana {

struct PartGroup {
  std::string name;
  std::vector<std::string> ids;
};
// The catalog's groups in display order, then one action_<id> part per loaded action ("Actions").
std::vector<PartGroup> prompt_part_groups(const std::vector<engine::Action>& actions);
// Description shown for a part (catalog text; actions: their own description).
std::string part_description(std::string_view id, const std::vector<engine::Action>& actions);

// Variables used in `text` that the part does not allow (never sent).
std::vector<std::string> unknown_variables(std::string_view part_id, std::string_view text);

struct PreviewInput {
  const GameProfile* profile = nullptr;
  std::vector<characters::CharacterRow> rows;  // the profile's characters list (samples come first)
  std::string player_name = "Player";
  prompts::Vars common;                        // game, game_name, language... (conversation settings)
  std::vector<engine::Action> actions;
  std::string active_actions;
  int context_size = 8192;
};
// One sample conversation: the first character (two in a group) of the list, else sample ones; a
// short exchange, one memory, one context block per character and one world block.
prompts::BuiltPrompt build_preview(prompts::PromptParts& parts, const prompts::TokenCounter& tokens, const PreviewInput& in,
                                   bool group);
// "### system" / "### user" / "### assistant" sections, as the model receives them.
std::string preview_text(const prompts::BuiltPrompt& built);

// Prompts tab: the part `id` alone, as the model would receive it, its variables filled with
// values from a sample conversation (one-on-one, or a group for the group parts) and sample event values. Unknown
// variables stay visible as {name}. Action parts get their action's keyword as {key}. Always a value (optional kept
// for a part that would have no preview).
std::optional<std::string> preview_part(prompts::PromptParts& parts, const prompts::TokenCounter& tokens, const PreviewInput& in,
                                        std::string_view id);

}  // namespace ulana
