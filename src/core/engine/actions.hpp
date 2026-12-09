// Keyword actions. Files: games/generic/actions/ (built-ins), games/<id>/actions/ (the game's),
// user/games/<id>/actions/ (the user's); a later folder replaces an action with the same identifier.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "core/fs/fs.hpp"

namespace ulana::engine {

struct Action {
  std::string identifier;  // lowercased
  std::string name;
  std::string key;         // "Follow": the reply starts a sentence with "Follow:" (case-sensitive)
  std::string description;
  std::string prompt;      // default text of the part action_<identifier> ({key}, {name}, {player_name})
  std::string info_text;   // built-ins: the reason given when it ends / leaves ({name})
  bool is_interrupting = false;
  bool one_on_one = true;
  bool multi_npc = false;
  bool radiant = false;
  bool builtin = false;    // handled by ULANA (end_conversation, leave), never sent to the game
};

inline constexpr std::string_view kEndConversation = "end_conversation";
inline constexpr std::string_view kLeave = "leave";

// Actions of one file (an object or a list of objects); invalid entries are skipped with a warning.
std::vector<Action> parse_actions(std::string_view json_text, std::string_view file_name);
// Every *.json of the folders, in order; same identifier: the later one wins.
std::vector<Action> load_actions(IFileSystem& fs, const std::vector<std::filesystem::path>& folders);

// active_actions setting: "all", or identifiers separated by commas (spaces ignored, any case).
bool action_active(std::string_view active_setting, std::string_view identifier);
// Whether the participants react to a game event of this kind. The setting is "default"
// (the kinds the mod declared with react: true), "all", "none", or kinds separated by commas.
bool event_reacts(std::string_view reacting_setting, std::string_view kind, const std::vector<std::string>& mod_defaults);
// The setting after turning one action on or off (Actions tab): "" when every action of `all` is on,
// "none" when none is, else the identifiers that are on, in the order of `all`, separated by ", ".
std::string active_actions_with(const std::vector<Action>& all, std::string_view active_setting, std::string_view identifier,
                                bool on);

// Enabled for a conversation: in the setting and allowed in this conversation type.
std::vector<const Action*> enabled_actions(const std::vector<Action>& all, std::string_view active_setting, bool group);

// The player's line is exactly an action keyword (punctuation removed, any case): the keyword shortcut.
bool is_keyword_line(std::string_view player_text, std::string_view key);

}  // namespace ulana::engine
