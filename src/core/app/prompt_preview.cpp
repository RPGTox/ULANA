#include "core/app/prompt_preview.hpp"

#include <algorithm>

#include "core/characters/matcher.hpp"
#include "core/text.hpp"

namespace ulana {

std::vector<PartGroup> prompt_part_groups(const std::vector<engine::Action>& actions) {
  std::vector<PartGroup> out;
  auto group_of = [&](const std::string& name) -> PartGroup& {
    for (auto& g : out)
      if (g.name == name) return g;
    out.push_back({name, {}});
    return out.back();
  };
  for (const auto& d : prompts::part_catalog()) group_of(d.group).ids.push_back(d.id);
  for (const auto& a : actions) group_of("Actions").ids.push_back("action_" + a.identifier);
  return out;
}

std::string part_description(std::string_view id, const std::vector<engine::Action>& actions) {
  if (const auto* d = prompts::find_part(id)) return d->description;
  for (const auto& a : actions)
    if ("action_" + a.identifier == id)
      return "Instructions of the action \"" + a.name + "\" (keyword " + a.key + "). " + a.description;
  return {};
}

std::vector<std::string> unknown_variables(std::string_view part_id, std::string_view text) {
  const auto allowed = prompts::allowed_variables(part_id);
  std::vector<std::string> out;
  for (const auto& v : prompts::variables_in(text))
    if (!allowed.allows(v)) out.push_back(v);
  return out;
}

namespace {
// Sample characters when the profile has no list (generic): neutral names, no game.
std::vector<characters::CharacterRow> sample_rows(const std::vector<characters::CharacterRow>& rows, std::size_t n) {
  std::vector<characters::CharacterRow> out;
  for (const auto& r : rows)
    if (out.size() < n && !trim(r.name).empty()) out.push_back(r);
  const characters::CharacterRow fallback[] = {{"Mara", "", "", "elf", "female", "", "", {}},
                                               {"Doran", "", "", "dwarf", "male", "", "", {}}};
  for (const auto& f : fallback)
    if (out.size() < n && std::none_of(out.begin(), out.end(), [&](const auto& r) { return r.name == f.name; })) out.push_back(f);
  return out;
}
}  // namespace

prompts::BuiltPrompt build_preview(prompts::PromptParts& parts, const prompts::TokenCounter& tokens, const PreviewInput& in,
                                   bool group) {
  GameProfile fallback_profile;
  const GameProfile& profile = in.profile ? *in.profile : fallback_profile;
  const auto npc_rows = sample_rows(in.rows, group ? 2 : 1);

  prompts::PromptInput p;
  p.group = group;
  p.common = in.common;
  p.context_size = in.context_size;
  // NPCs in join order, then the player (as a conversation builds them).
  for (const auto& row : npc_rows) {
    engine::CharacterFacts f;
    f.name = row.name;
    prompts::PromptCharacter pc;
    pc.character = characters::resolve(f, in.rows.empty() ? npc_rows : in.rows, profile, false);
    p.participants.push_back(std::move(pc));
  }
  {
    engine::CharacterFacts f;
    f.name = trim(in.player_name).empty() ? "Player" : std::string(trim(in.player_name));
    f.is_player = true;
    prompts::PromptCharacter pc;
    pc.character = characters::resolve(f, in.rows, profile, true);
    pc.is_player = true;
    p.participants.push_back(std::move(pc));
  }
  const auto& first = p.participants.front().character;
  const auto& player = p.participants.back().character;

  // Sample data (not prompt text): one memory, one block each, one world block, a short exchange.
  const std::string header = prompts::render(parts.text("memory_header_one"), {{"names", first.name}}, prompts::RenderMode::Preview).text;
  p.memory_variants = {header + "\n" + first.name + " met " + player.name + " on the road and they travelled together.", ""};
  p.participants.front().blocks = {{"sample", first.name + " is resting by the fire.", 50, engine::ContextBlock::Ttl::Conversation}};
  p.world_blocks = {{"weather", "It is a calm evening.", 50, engine::ContextBlock::Ttl::Conversation}};
  for (const auto* a : engine::enabled_actions(in.actions, in.active_actions, group)) p.actions.push_back({a->identifier, a->key});
  p.history.push_back({{}, {{player.key, player.name, "Hello. How are you today?", false, false}}});
  p.history.push_back({{}, {{first.key, first.name, "Well enough, thank you.", false, false}}});
  p.history.push_back({{}, {{player.key, player.name, "Shall we go on?", false, false}}});
  return prompts::build_prompt(p, parts, tokens, prompts::RenderMode::Preview);
}

std::optional<std::string> preview_part(prompts::PromptParts& parts, const prompts::TokenCounter& tokens, const PreviewInput& in,
                                        std::string_view id) {
  const bool group = id.find("group") != std::string_view::npos;
  const prompts::BuiltPrompt built = build_preview(parts, tokens, in, group);
  prompts::Vars v = built.main_vars;
  for (const auto& [k, val] : in.common) v.emplace(k, val);

  // Sample values of the variables that only events, lines and helpers have.
  const auto npcs = sample_rows(in.rows, 2);
  const std::string first = npcs.empty() ? "Mara" : npcs[0].name;
  const std::string second = npcs.size() > 1 ? npcs[1].name : "Doran";
  const std::string player = v.contains("player_name") && !v["player_name"].empty() ? v["player_name"] : "Player";
  const auto line = [&](std::string_view part, std::size_t i) {
    const auto lines = prompts::part_lines(parts, part);
    return i < lines.size() ? lines[i] : std::string();
  };
  // An action part's {key}: that action's keyword.
  std::string action_key = "Follow";
  for (const auto& a : in.actions)
    if (id == "action_" + a.identifier && !a.key.empty()) action_key = a.key;
  const std::string race = npcs.empty() ? "" : npcs[0].race;
  const std::string gender = npcs.empty() ? "" : npcs[0].gender;
  const prompts::Vars samples{
      {"name", first},
      {"names", v.contains("names") ? v["names"] : first},
      {"race", race.empty() ? "elf" : race},
      {"gender_word", prompts::gender_word(gender, parts)},
      {"bio", first + " is a traveller who knows the roads well."},
      {"trust_word", line("trust_words", 2)},
      {"armour", "a leather armour"},
      {"weapons", "a short sword"},
      {"speaker", player},
      {"text", id == "context_block_line" ? first + " is resting by the fire."
               : id == "event_line"       ? player + " picks up a lantern."
                                          : "Shall we go on?"},
      {"reason", "they were called away"},
      {"location", "the old mill"},
      {"time", "8"},
      {"time_group", prompts::time_group(20, parts)},
      {"action", "Follow"},
      {"key", action_key},
      {"old_player", player},
      {"new_player", second},
      {"speakers", first + ": / " + second + ":"},
      {"conversation_summary", first + " met " + player + " on the road and they travelled together."},
      {"conversation_summaries", first + " met " + player + " on the road and they travelled together."},
  };
  for (const auto& [k, val] : samples) v.emplace(k, val);  // the sample conversation's own values come first
  if (id == "speaker_prefix") v["name"] = first;

  const prompts::AllowedVars allowed = prompts::allowed_variables(id);
  static const std::vector<std::string> kBlockVars = {"context", "contexts", "player_context", "world_context", "memories"};
  const bool main = id == "main_one_on_one" || id == "main_group";
  return prompts::render(parts.text(id), v, prompts::RenderMode::Preview, &allowed, main ? &kBlockVars : nullptr).text;
}

std::string preview_text(const prompts::BuiltPrompt& built) {
  std::string out;
  for (const auto& m : built.messages) out += (out.empty() ? "" : "\n\n") + std::string("### ") + m.role + "\n" + m.content;
  return out;
}

}  // namespace ulana
