// [Conversation] and [Memory] settings, scope game, Conversation tab.
#include "core/config/catalog.hpp"

namespace ulana {

namespace {
SettingDefinition conv(std::string section, std::string id, SettingType type, std::string name, std::string description,
                       SettingValue def) {
  SettingDefinition d;
  d.id = std::move(id);
  d.section = std::move(section);
  d.tab = Tab::Conversation;
  d.scope = Scope::Game;
  d.type = type;
  d.name = std::move(name);
  d.description = std::move(description);
  d.default_value = std::move(def);
  return d;
}
SettingDefinition num(std::string section, std::string id, SettingType type, std::string name, std::string description,
                      SettingValue def, double min, double max, bool advanced = false) {
  SettingDefinition d = conv(std::move(section), std::move(id), type, std::move(name), std::move(description), std::move(def));
  d.min = min;
  d.max = max;
  d.advanced = advanced;
  return d;
}
SettingDefinition sel(std::string section, std::string id, std::string name, std::string description, std::string def,
                      std::vector<std::string> options, bool advanced = false) {
  SettingDefinition d = conv(std::move(section), std::move(id), SettingType::Selection, std::move(name), std::move(description),
                             std::move(def));
  d.options = std::move(options);
  d.advanced = advanced;
  return d;
}
SettingDefinition in_group(std::string group, SettingDefinition d) {
  d.group = std::move(group);
  return d;
}
// Shown only while the selection `id` has `value` (the threshold of the other mode is hidden).
SettingDefinition shown_when(std::string id, std::string value, SettingDefinition d) {
  d.shown_if = std::move(id);
  d.shown_if_value = std::move(value);
  return d;
}

SettingDefinition stepped(double step, SettingDefinition d) {
  d.step = step;
  return d;
}

SettingDefinition adv(SettingDefinition d) {
  d.advanced = true;
  return d;
}
}  // namespace

void register_conversation_settings(Catalog& c) {
  const std::string s = "Conversation";
  c.set_section_description(s, "How conversations flow: greetings, reply length, events, reactions and character switching.");

  c.add(in_group("Turns", conv(s, "player_name", SettingType::String, "Player name (empty: determined by game mod, else \"Player\")",
             "The character you play: its name in the prompts and in the participants panel.",
             std::string(""))));
  // The only switch for how a conversation starts ("Greeting" off was migrated to it).
  c.add(in_group("Turns", conv(s, "player_speaks_first", SettingType::Bool, "You speak first",
             "On: the conversation waits for your first line. Off: in a one-on-one conversation the character greets "
             "you first (in a group nobody greets).", false)));
  c.add(in_group("Turns", num(s, "number_words_tts", SettingType::Int, "Words per voice line",
            "Short sentences are merged until a voice line has at least this many words (fewer, longer lines).",
            std::int64_t{3}, 1, 50)));
  c.add(in_group("Turns", num(s, "max_response_sentences_single", SettingType::Int, "Sentences per reply (one-on-one)",
            "The most sentences a character says before it is your turn again.", std::int64_t{4}, 1, 50)));
  c.add(in_group("Turns", num(s, "max_response_sentences_multi", SettingType::Int, "Sentences per reply (group)",
            "The most sentences the characters say together before it is your turn again.", std::int64_t{12}, 1, 100)));
  c.add(in_group("Turns", conv(s, "allow_interruption", SettingType::Bool, "Interrupt the characters",
             "Speaking or typing while a character talks stops it and makes it your turn.", true)));
  c.add(in_group("Turns", adv(conv(s, "end_conversation_keywords", SettingType::String, "Goodbye words",
                 "Comma-separated words that end the conversation when you say them (or dismiss the character you name).",
                 std::string("goodbye, bye, good-bye, good bye, good-by, good by, good to buy")))));
  c.add(in_group("Turns", adv(conv(s, "filter_greeting_commonalities", SettingType::Bool, "Greeting filter (experimental)",
                 "Removes repeated \"long time no see\" / \"what brings you here\" lines (English only).", false))));
  c.add(in_group("Narration", sel(s, "narration_handling", "Narrations",
            "What to do with actions written in brackets, like (draws her sword): cut (not spoken, default), "
            "speaker (spoken by the character), narrator (spoken by the narrator voice), off (no special handling).",
            "cut", {"cut", "speaker", "narrator", "off"})));
  c.add(in_group("Narration", adv(conv(s, "narration_start_indicators", SettingType::String, "Narration start characters",
                 "Characters that start a narration.", std::string("*([")))));
  c.add(in_group("Narration", adv(conv(s, "narration_end_indicators", SettingType::String, "Narration end characters",
                 "Characters that end a narration.", std::string("*)]")))));
  c.add(in_group("Narration", adv(conv(s, "speech_start_indicators", SettingType::String, "Speech start characters",
                 "Characters that start spoken text inside a narration.", std::string("\"")))));
  c.add(in_group("Narration", adv(conv(s, "speech_end_indicators", SettingType::String, "Speech end characters",
                 "Characters that end spoken text inside a narration.", std::string("\"")))));
  c.add(in_group("Events and reactions", num(s, "max_count_events", SettingType::Int, "Events per message",
            "The most in-game events sent with one message, newest kept. 0 = no limit.", std::int64_t{5}, 0, 100)));
  c.add(in_group("Events and reactions", adv(num(s, "events_refresh_time_s", SettingType::Float, "Event refresh time (s)",
                "While ULANA waits for you, game events newer than this are sent with your next line.", 10.0, 0.0, 600.0))));
  c.add(in_group("Events and reactions", adv(conv(s, "hourly_time", SettingType::Bool, "Hourly time events",
                 "Tell the characters the in-game hour when it changes (otherwise only the part of the day).", false))));
  c.add(in_group("Events and reactions", adv(conv(s, "reaction_merge", SettingType::Bool, "Merge reactions",
                 "Reactions that wait together become one message.", true))));
  c.add(in_group("Switching the character you play", adv(num(s, "switch_debounce_s", SettingType::Float, "Switch delay (s)",
                "A change of the character you control applies once it has stayed the same this long.", 1.0, 0.0, 10.0))));
  c.add(in_group("Switching the character you play", adv(conv(s, "switch_reminder", SettingType::Bool, "Reminder after a switch",
                 "The first message after a switch reminds the model who now speaks to the characters (helps small models).",
                 true))));
  c.add(in_group("Switching the character you play", adv(conv(s, "switch_keep_other_lines", SettingType::Bool, "Keep queued lines after a switch",
                 "Lines of other characters already prepared before a switch are still spoken. Off: dropped, and the "
                 "characters react to the switch.",
                 false))));
  c.add(in_group("Switching the character you play", sel(s, "switch_unknown_distance", "Switch: unknown distance",
            "When you switch to a character who is not in the conversation and ULANA cannot tell whether it is near: "
            "near (it joins and takes the lead) or far (the conversation ends).",
            "near", {"near", "far"}, true)));
  c.add(in_group("Switching the character you play", adv(num(s, "earshot_distance_m", SettingType::Float, "Earshot distance (m)",
                "Farther than this from every character of the conversation counts as far.", 100.0, 1.0, 500.0))));
  {
    // Edited with the checkboxes of the Actions tab (its own page), not as a text field.
    SettingDefinition d = conv(s, "active_actions", SettingType::String, "Active actions",
                               "Comma-separated identifiers of the actions characters may use (built-ins: end_conversation in "
                               "one-on-one, leave in groups; e.g. follow); empty = all actions of this game; none = no action.",
                               std::string(""));
    d.tab = Tab::Actions;
    d.hidden = true;
    c.add(in_group("Actions", std::move(d)));
  }
}

// What ULANA asks a game mod. Only the context wait is a row of the Conversation tab; the
// others are chosen in the Game Mod tab.
void register_game_mod_settings(Catalog& c) {
  const std::string s = "Conversation";
  const auto chosen_in_game_mod_tab = [](SettingDefinition d) {
    d.hidden = true;
    return in_group("Game mod", std::move(d));
  };
  {
    SettingDefinition d = conv(s, "context_wait_ms", SettingType::Int, "Wait for the game's context (ms)",
                               "For a game whose mod gives context: how long a model call waits for fresh context before "
                               "it uses the last known one.",
                               std::int64_t{300});
    d.min = 0;
    d.max = 2000;
    d.advanced = true;
    c.add(in_group("Game mod", d));
  }
  c.add(chosen_in_game_mod_tab(adv(conv(s, "tracked_events", SettingType::String, "Game events told to the characters",
            "For a game whose mod reports events: \"all\", or the event kinds separated by commas. Chosen in the Game "
            "Mod tab.",
            std::string("all")))));
  c.add(chosen_in_game_mod_tab(adv(conv(s, "reacting_events", SettingType::String, "Game events the characters react to",
            "For a game whose mod reports events: the kinds the participants react to at once (the others are told "
            "with the next message). \"default\" (the kinds the mod suggests), \"all\", \"none\", or kinds separated "
            "by commas. Chosen in the Game Mod tab.",
            std::string("default")))));
  c.add(chosen_in_game_mod_tab(adv(conv(s, "context_off_player", SettingType::String,
            "Character context off for the player character",
            "For a game whose mod declares character context: the kinds the mod must not send about the character you "
            "play, separated by commas. Chosen in the Game Mod tab.",
            std::string()))));
  c.add(chosen_in_game_mod_tab(adv(conv(s, "context_off_npcs", SettingType::String, "Character context off for NPCs",
            "For a game whose mod declares character context: the kinds the mod must not send about the other "
            "characters, separated by commas. Chosen in the Game Mod tab.",
            std::string()))));
  c.add(chosen_in_game_mod_tab(adv(conv(s, "context_off_world", SettingType::String, "World context off",
            "For a game whose mod declares world context: the kinds (location, time, weather) the mod must not send, "
            "separated by commas. Chosen in the Game Mod tab.",
            std::string()))));
  // Game events that other mods send through the game mod's API.
  c.add(chosen_in_game_mod_tab(adv(conv(s, "external_events", SettingType::Bool, "External mods game_event",
            "For a game whose mod forwards events from other mods: the characters are told of them. Each such mod "
            "decides whether the participants react. Chosen in the Game Mod tab.",
            true))));
}

void register_memory_settings(Catalog& c) {
  const std::string s = "Memory";
  c.set_section_description(s, "What characters remember, and what happens to a conversation left unfinished.");

  c.add(in_group("Memories", adv(conv(s, "world", SettingType::String, "World",
                 "Memories folder of this game. Use another name to keep separate memories per playthrough.",
                 std::string("default")))));
  // One switch per conversation type (was "save_memories" for both, migrated).
  c.add(in_group("Memories", conv(s, "save_memories_one_on_one", SettingType::Bool, "Save memories (one-on-one)",
             "Off: characters still remember what they already knew, but one-on-one conversations are not written "
             "to their memories (no record, no summary).",
             true)));
  c.add(in_group("Memories", conv(s, "save_memories_group", SettingType::Bool, "Save memories (groups)",
             "Same for group conversations.",
             true)));
  c.add(in_group("Memories", conv(s, "save_memories_radiant", SettingType::Bool, "Save memories (radiant conversations)",
             "Same for conversations between characters without you (radiant conversations, coming in a later "
             "version).",
             true)));
  c.add(in_group("Memories", adv(num(s, "min_messages_to_remember", SettingType::Int, "Lines to remember a conversation",
                "Shorter conversations are recorded but not summarized into memories.", std::int64_t{5}, 1, 100))));
  // Two ways to keep memories in the context.
  c.add(in_group("Memories", sel(s, "memory_limit_mode", "When memories are too long",
            "condense: a character's older memories are condensed when they pass \"Memory size\" (default).\n"
            "end_conversation: memories are never condensed; a conversation ends (saved and remembered) when a "
            "character's memories and the conversation so far pass \"Memory size to end a conversation\". The "
            "overlay says why; a new conversation can start at once.",
            "condense", {"condense", "end_conversation"})));
  // Defaults: about 35 % and 70 % of a 4096-token context, in steps of 100.
  c.add(in_group("Memories", shown_when("memory_limit_mode", "condense", adv(stepped(100, num(s, "max_memory_tokens", SettingType::Int,
                "Memory size (tokens)",
                "Above this size (and at most 30 % of the context), a character's older memories are condensed.",
                std::int64_t{1400}, 100, 100000))))));
  c.add(in_group("Memories", shown_when("memory_limit_mode", "end_conversation", adv(stepped(100, num(s, "memory_end_tokens", SettingType::Int,
                "Memory size to end a conversation (tokens)",
                "A conversation ends when a character's memories and the conversation so far pass this size.",
                std::int64_t{2900}, 200, 100000))))));
  // Experimental, off by default, no "auto".
  c.add(in_group("Unfinished conversations", sel(s, "save_aware_trimming", "Follow the game's saves (experimental)",
            "on: an unfinished conversation keeps only what was said up to the last save of the game (also after a "
            "crash). off: a conversation left by a reload or by quitting the game is not kept. Not taken back by a "
            "reload: what a character remembered when it left the conversation, and what "
            "was saved when a long conversation was shortened.",
            "off", {"off", "on"})));
  c.add(in_group("Unfinished conversations", conv(s, "crash_recovery", SettingType::Bool, "Crash recovery",
             "After a crash, keep the whole unfinished conversation (even with \"Follow the game's saves\"). Off: "
             "what is not kept is deleted. A reload is not a crash: it is not kept by this setting.",
             false)));
}

// Manual mode (no game mod). Defaults false for games with a game mod
// (App::switch_game).
void register_manual_settings(Catalog& c) {
  const std::string s = "Conversation";
  c.add(in_group("Manual mode", conv(s, "manual_create_characters", SettingType::Bool, "Create characters",
             "Without a game mod: when you add a name ULANA does not know, let you give its race, gender and voice and "
             "save it as one of your characters (user/games/<game>/character_overrides/manual.csv).",
             true)));
  c.add(in_group("Manual mode", conv(s, "manual_show_switching", SettingType::Bool, "Show \"Play as\"",
             "Without a game mod: show \"Play as\" in the participants panel, to switch the character you play during a "
             "conversation.",
             true)));
}

}  // namespace ulana
