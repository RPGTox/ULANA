#include "core/prompts/prompt_parts.hpp"

#include <algorithm>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::prompts {

namespace {
// Variables of the main conversation prompts, the context variables included.
const std::vector<std::string> kMain = {"name", "names", "names_w_player", "player_name", "player_description",
                                        "player_equipment", "equipment", "bio", "bios", "character_identities", "trust",
                                        "location", "time", "time_group", "weather", "lore", "actions",
                                        "conversation_summary", "conversation_summaries", "memories", "context", "contexts",
                                        "player_context", "world_context", "csv_*"};
const std::vector<std::string> kSummary = {"name", "player_name", "character_identities"};

std::vector<PartDef> build_catalog() {
  std::vector<PartDef> c;
  auto add = [&](std::string id, std::string group, std::string description, std::vector<std::string> vars) {
    c.push_back({std::move(id), std::move(group), std::move(description), std::move(vars)});
  };
  // Main prompts
  add("main_one_on_one", "Main prompts", "Instructions for a conversation with one character.", kMain);
  add("main_group", "Main prompts", "Instructions for a conversation with several characters.", kMain);
  add("thinking_off", "Main prompts",
      "Added to the end of every request when \"Turn thinking off\" is on (LLM tab), for thinking models.", {});
  add("summary", "Main prompts", "Instructions to summarize a finished conversation into memories.", kSummary);
  add("condense", "Main prompts", "Instructions to condense old memories into one paragraph.", kSummary);
  add("summary_transcript_line", "Main prompts", "One line of the conversation as given to the summary.", {"speaker", "text"});
  // Characters
  add("identity_line", "Characters", "One character's identity in {character_identities}.", {"name", "gender_word", "race"});
  add("identity_line_no_race", "Characters", "Identity of a character whose race is unknown.", {"name", "gender_word"});
  add("identity_separator", "Characters", "Text between two identity lines.", {});
  add("gender_words", "Characters", "Words for male, female and other, one per line.", {});
  add("bio_group_entry", "Characters", "One character's background in {bios} (group conversations).", {"name", "bio"});
  add("generic_bio", "Characters", "Background of a character missing from the characters list.", {"name", "gender_word", "race"});
  add("generic_bio_no_race", "Characters",
      "Background of a character missing from the list whose race is unknown or already in its name.",
      {"name", "gender_word"});
  add("list_join", "Characters", "How lists are joined: first line between items, second line before the last item.", {});
  add("list_join_or", "Characters", "How lists of choices are joined ({speakers}): first line between items, second line before the last.", {});
  add("trust_words", "Characters", "Trust words, one per line: stranger, acquaintance, friend, close friend, lover, enemy.", {});
  add("trust_entry", "Characters", "One entry of {trust}.", {"trust_word", "name"});
  add("equipment_line", "Characters", "What a character wears and uses: three lines (armour only, weapons only, both).",
      {"name", "armour", "weapons"});
  // Memories
  add("memories_one_on_one", "Memories", "{memories} of a one-on-one prompt; left out when the character remembers nothing.",
      {"name", "player_name", "conversation_summary"});
  add("memories_group", "Memories", "{memories} of a group prompt; left out when nobody remembers anything.",
      {"name", "names", "player_name", "conversation_summaries"});
  add("memory_header_one", "Memories", "Heading of the memories of one character.", {"names"});
  add("memory_header_many", "Memories", "Heading of memories shared by several characters.", {"names"});
  // Context
  add("context_character_header", "Context", "Heading of a character's context blocks.", {"name"});
  add("context_block_line", "Context", "One context block.", {"text"});
  add("world_context_header", "Context", "Heading of the world context (location, time, situation).", {});
  add("time_group_words", "Context", "Parts of the day, one per line: night, early morning, morning, afternoon, early "
                                     "evening, late evening.", {});
  add("default_location", "Context", "Location used before the game reports one.", {});
  // Events
  add("narration_markers", "Events", "Characters around events and actions: first line opens, second line closes.", {});
  add("event_line", "Events", "One in-game event before a line.", {"text"});
  add("event_joins", "Events", "A character joins the conversation.", {"name", "reason"});
  add("event_leaves", "Events", "A character leaves the conversation.", {"name", "reason"});
  add("event_location", "Events", "The location changed.", {"location"});
  add("event_time", "Events", "The time changed.", {"time", "time_group"});
  add("event_combat_on", "Events", "A character is now in combat.", {"name"});
  add("event_combat_off", "Events", "A character is no longer in combat.", {"name"});
  add("event_attacking", "Events", "A character attacks the player character.", {"name", "player_name"});
  add("event_not_attacking", "Events", "A character no longer attacks the player character.", {"name", "player_name"});
  add("event_trust_change", "Events", "The relationship changed.", {"name", "player_name", "trust_word"});
  add("event_interrupting", "Events", "The player character interrupted the characters.", {"player_name"});
  add("nudge", "Events", "Asks the characters to react or speak again.", {"names"});
  add("action_failed", "Events", "An action could not be done in the game.", {"name", "action", "reason"});
  add("vanilla_line", "Events", "A line said through the game's own dialogue system.", {"speaker", "text"});
  add("left_speaker_line", "Events", "A line said by a character who has left the conversation.", {"name", "text"});
  add("greeting", "Events", "The player character's greeting at the start of a one-on-one conversation.",
      {"name", "player_name"});
  // Switching
  add("switch_steps_in", "Switching", "A character who was not in the conversation steps in as the player character.",
      {"new_player", "names"});
  add("speaker_prefix", "Switching", "How a reply starts for one speaker, listed in {speakers}.", {"name"});
  add("switch_reminder", "Switching", "Reminder added to the first message after a switch.", {"new_player", "speakers"});
  add("retry_reminder", "Switching", "Reminder added when a reply is asked again after an invalid one.", {"player_name", "speakers"});
  // Actions
  add("actions_header", "Actions", "Before the actions' instructions in {actions} (left out when no action is enabled).",
      {"name", "player_name"});
  add("actions_join", "Actions", "Text after each action's instructions in {actions} (a line break by default).", {});
  add("actions_footer", "Actions", "After all the actions' instructions in {actions}, once (left out when no action is enabled).",
      {"name", "player_name"});
  // Spoken (said by characters, never sent to the model)
  add("goodbye_line", "Spoken", "What a character says when the conversation ends.", {"name", "player_name"});
  add("collecting_thoughts_line", "Spoken", "What a character says before ULANA makes room in a long conversation.",
      {"name"});
  add("error_line", "Spoken", "What a character says when the model cannot answer.", {"name"});
  return c;
}
}  // namespace

const std::vector<PartDef>& part_catalog() {
  static const std::vector<PartDef> catalog = build_catalog();
  return catalog;
}

const PartDef* find_part(std::string_view id) {
  for (const auto& p : part_catalog())
    if (p.id == id) return &p;
  return nullptr;
}

const std::vector<std::string>& common_variables() {
  static const std::vector<std::string> v = {"game", "game_name", "world_name", "language"};
  return v;
}

AllowedVars allowed_variables(std::string_view id) {
  AllowedVars a;
  a.names = common_variables();
  if (const PartDef* d = find_part(id)) {
    a.names.insert(a.names.end(), d->variables.begin(), d->variables.end());
  } else if (id.substr(0, 7) == "action_") {
    a.names.insert(a.names.end(), {"key", "name", "player_name"});
  }
  return a;
}

PromptParts::PromptParts(IFileSystem& fs, Folders folders, std::function<void(const std::string&)> notify)
    : fs_(fs), folders_(std::move(folders)), notify_(std::move(notify)) {}

void PromptParts::set_folders(Folders folders) {
  std::lock_guard lock(mutex_);
  folders_ = std::move(folders);
  cache_.clear();
  missing_told_.clear();
}

std::filesystem::path PromptParts::file(const std::filesystem::path& dir, std::string_view id) const {
  return dir / path_from_utf8(std::string(id) + ".txt");
}

PromptParts::Cached PromptParts::load(std::string_view id) {
  if (auto it = overrides_.find(id); it != overrides_.end()) return Cached{{}, {}, PartSource::User, it->second};
  const std::pair<const std::filesystem::path*, PartSource> order[] = {
      {&folders_.user, PartSource::User}, {&folders_.profile, PartSource::Profile}, {&folders_.generic, PartSource::Generic}};
  for (const auto& [dir, src] : order) {
    if (dir->empty()) continue;
    const auto p = file(*dir, id);
    auto st = fs_.stat(p);
    if (!st || st->is_directory) continue;
    auto it = cache_.find(id);
    if (it != cache_.end() && it->second.path == p && it->second.time == st->write_time) return it->second;
    auto t = fs_.read_text(p);
    if (!t) continue;
    std::string text = std::move(*t);
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);  // BOM written by some editors
    std::erase(text, '\r');
    // A part file ends with a line break when edited by hand: not part of the text.
    if (!text.empty() && text.back() == '\n') text.pop_back();
    return Cached{p, st->write_time, src, std::move(text)};
  }
  if (auto it = runtime_.find(id); it != runtime_.end()) return Cached{{}, {}, PartSource::Profile, it->second};
  return Cached{};
}

void PromptParts::set_override(std::string_view id, std::optional<std::string> text) {
  std::lock_guard lock(mutex_);
  if (text) overrides_[std::string(id)] = std::move(*text);
  else if (auto it = overrides_.find(id); it != overrides_.end()) overrides_.erase(it);
  cache_.erase(std::string(id));
}

void PromptParts::set_runtime_defaults(std::map<std::string, std::string> defaults) {
  std::lock_guard lock(mutex_);
  runtime_.clear();
  for (auto& [k, v] : defaults) runtime_.emplace(k, std::move(v));
  cache_.clear();
  missing_told_.clear();
}

std::string PromptParts::text(std::string_view id) {
  std::lock_guard lock(mutex_);
  Cached c = load(id);
  if (c.source == PartSource::Missing) {
    if (!missing_told_[std::string(id)]) {
      missing_told_[std::string(id)] = true;
      log::warn("prompts", "prompt part '{}' not found in the game profile or the generic profile", std::string(id));
      if (notify_) notify_("Prompt part '" + std::string(id) + "' is missing (games/generic/prompts).");
    }
    cache_.erase(std::string(id));
    return {};
  }
  cache_[std::string(id)] = c;
  return c.text;
}

PartSource PromptParts::source(std::string_view id) {
  std::lock_guard lock(mutex_);
  // From the files: an unsaved preview text does not make a part "edited".
  auto saved = std::move(overrides_);
  overrides_.clear();
  const PartSource src = load(id).source;
  overrides_ = std::move(saved);
  return src;
}

std::string PromptParts::default_text(std::string_view id) {
  std::lock_guard lock(mutex_);
  Folders saved = folders_;
  auto saved_overrides = std::move(overrides_);
  overrides_.clear();
  folders_.user.clear();
  Cached c = load(id);
  folders_ = std::move(saved);
  overrides_ = std::move(saved_overrides);
  return c.text;
}

bool PromptParts::write_user(std::string_view id, std::string_view text) {
  std::lock_guard lock(mutex_);
  if (folders_.user.empty()) return false;
  if (!fs_.create_directories(folders_.user, "prompts")) return false;
  std::string data(text);
  data += '\n';
  const bool ok = fs_.write_atomic(file(folders_.user, id), data, "prompts").has_value();
  cache_.erase(std::string(id));
  return ok;
}

bool PromptParts::reset_to_default(std::string_view id) {
  std::lock_guard lock(mutex_);
  if (folders_.user.empty()) return false;
  const auto p = file(folders_.user, id);
  cache_.erase(std::string(id));
  if (!fs_.exists(p)) return true;
  return fs_.remove(p, "prompts").has_value();
}

}  // namespace ulana::prompts
