// Prompt builder: a pure
// function from a snapshot of the conversation to the messages sent to the model. Roles come from
// the CURRENT participants on every build (never stored): lines of the current player are
// user messages, lines of current NPCs assistant messages ("Name: " prefixed), lines of characters
// who are no longer in the conversation user messages through `left_speaker_line`. Every text comes
// from a prompt part. Budget: system message <= 45 % of the context; cut order: lowest
// priority context blocks, then oldest memories, then lore; bios, identities and the conversation
// are never cut.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/characters/character.hpp"
#include "core/engine/requests.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "core/prompts/token_estimate.hpp"

namespace ulana::prompts {

enum class Trust { Stranger, Acquaintance, Friend, CloseFriend, Lover, Enemy };  // trust_words lines

struct PromptCharacter {
  characters::Character character;
  bool is_player = false;
  Trust trust = Trust::Stranger;            // NPCs: towards the current player
  std::string description_override;         // player: the game's description wins over the bio
  std::vector<std::string> armour, weapons;  // equipment, may be empty
  std::vector<engine::ContextBlock> blocks;  // context blocks, in arrival order
};

struct ActionPrompt {
  std::string identifier;  // part action_<identifier>
  std::string keyword;     // {key}
};

struct HistoryLine {
  std::string speaker_key;  // Character::key
  std::string speaker_name;
  std::string text;
  bool narration = false;
  bool vanilla = false;  // said through the game's own dialogue (vanilla_line part)
};

// One message of the history: events before it, then lines (a player line, or a reply that may hold
// several speakers). A turn with events only is a reaction.
struct HistoryTurn {
  std::vector<std::string> events;  // event texts (already rendered from their parts)
  std::vector<HistoryLine> lines;
};

struct PromptInput {
  bool group = false;  // main_group instead of main_one_on_one
  // Participants in the order they joined; the player character included (at most one).
  std::vector<PromptCharacter> participants;
  // World blocks. Three keys also fill variables: "location" ({location}), "time" ("14" or "14:30", 0-23:
  // {time}, {time_group}) and "weather" ({weather}). Such a block is not listed again in {world_context}
  // when the main prompt shows its variable; else location and time are listed through event_location
  // and event_time.
  std::vector<engine::ContextBlock> world_blocks;
  std::vector<HistoryTurn> history;
  // Memory text variants, full first, then dropping the oldest line each time, ending with "".
  std::vector<std::string> memory_variants;
  std::string lore;
  std::vector<ActionPrompt> actions;
  Vars common;  // game, game_name, world_name, language
  std::string last_user_reminder;  // appended to the last user message (switch / retry reminders)
  int context_size = 8192;         // tokens
  double system_share = 0.45;      // share of the context for the system prompt
};

struct Message {
  std::string role;  // system / user / assistant
  std::string content;
};

struct BuiltPrompt {
  std::vector<Message> messages;
  int tokens_estimate = 0;
  std::vector<std::string> cuts;      // what the budget removed
  std::vector<std::string> warnings;  // unknown variables, prompt still too long
  Vars main_vars;                     // the variables the main prompt was rendered with (Prompts tab preview)
};

BuiltPrompt build_prompt(const PromptInput& in, PromptParts& parts, const TokenCounter& tokens,
                         RenderMode mode = RenderMode::Send);

// Identities of everyone, the player included, in order ({character_identities}; summaries).
std::string character_identities(const std::vector<PromptCharacter>& participants, PromptParts& parts,
                                 const Vars& common = {}, RenderMode mode = RenderMode::Send);

// Helpers (used by the engine for event texts and tests).
std::string join_list(const std::vector<std::string>& items, PromptParts& parts);  // "A, B and C"
// Same, with the joiner from another part (e.g. "list_join_or": "A, B or C").
std::string join_list(const std::vector<std::string>& items, PromptParts& parts, std::string_view joiner_part);
std::vector<std::string> part_lines(PromptParts& parts, std::string_view id);
std::string gender_word(std::string_view gender, PromptParts& parts);
std::string time_group(int hour, PromptParts& parts);
int twelve_hour(int hour);                             // {time}
// The hour of a "time" block: "14" or "14:30", 0-23; nullopt when it is neither.
std::optional<int> parse_hour(std::string_view text);

}  // namespace ulana::prompts
