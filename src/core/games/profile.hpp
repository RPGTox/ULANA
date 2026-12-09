// GameProfile: a game's profile (game.json). Platform-specific
// values are resolved for the current platform key ("windows" / "linux") at load time.
#pragma once

#include "core/games/mod_settings.hpp"
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ulana {

enum class TextInputMode { KeyCapture, WindowFocus };

struct WindowRule {
  std::vector<std::string> exe;              // file names, compared case-insensitively on Windows
  std::optional<std::string> window_class;   // Windows class / X11 WM_CLASS
  std::optional<std::string> title_regex;    // ECMAScript, searched
};

// Voice data of a profile. Names, races and voice hints are
// compared after case folding (fold_name); gender is "male", "female" or empty (any).
struct VoiceFallback {
  std::string race;        // empty = any race
  std::string gender;      // empty = any gender
  std::string voice;
};
struct ProfileVoices {
  std::string default_male, default_female, narrator;  // empty = framework default
  std::vector<VoiceFallback> fallbacks;                // voice choice step 5, first match wins
  std::map<std::string, std::vector<std::string>> kokoro_by_race;        // folded race -> preset ids
  std::map<std::string, std::vector<std::string>> kokoro_by_voice_hint;  // folded voice hint -> preset ids
};

// How a game's character ids are compared. The id is
// kept after the last `keep_after_last` separator (BG3 "S_Player_Astarion_<uuid>" -> "<uuid>"),
// then compared case-insensitively. Empty separator = the id as sent.
// When matching against the characters list, leading zeros are ignored and, with `compare_last`, only the
// last N characters count (Skyrim form ids: 6, so the load-order byte does not matter). `partial_lengths`
// (Skyrim: 5, 4, 3) are the shorter tails tried, longest first, for the "partial id" steps of the matcher.
struct IdRule {
  std::string keep_after_last;
  std::size_t compare_last = 0;  // 0 = the whole id
  std::vector<std::size_t> partial_lengths;
};

struct GameProfile {
  std::string id;
  std::string display_name;
  std::optional<WindowRule> window;          // for the current platform; none = manual pick
  TextInputMode text_input_mode = TextInputMode::KeyCapture;
  std::map<std::string, std::string> hotkeys;           // action -> binding text
  std::set<std::string> keys_left_to_mod;               // actions
  std::vector<std::filesystem::path> transport_folders;  // current platform, ${VAR} expanded
  std::map<std::string, std::string> default_settings;  // setting id -> value text
  std::string language;                                 // ISO 639-1, empty = framework default
  ProfileVoices voices;
  // --- The characters list, lore, prompt parts and actions
  // sit at fixed paths in the profile folder: characters.csv, lore.txt, prompts/, actions/.
  std::string game_name;         // used by {game} and {game_name}; default: display_name
  std::string world_name;  // {world_name}: where the story takes place ("the Forgotten Realms, on the Sword Coast of Faerûn")
  IdRule id_rule;
  bool player_shares_id = false;  // every player character has the same id (Skyrim): match by name
  // --- The game has a ULANA game mod. Manual-mode extras (character creation, "Play as")
  // then default to off; the protocol uses it too.
  bool game_mod = false;
  // Made with "New game..." or imported (user/profiles/<id>), not shipped.
  bool user_made = false;
  // User made, with the id of a shipped game, which it replaces for this user.
  bool replaces_shipped = false;
  // --- Settings of the game's mod, shown in the Game Mod tab.
  std::vector<ModSetting> mod_settings;
};

inline const std::set<std::string>& hotkey_actions() {
  static const std::set<std::string> actions{"speak", "talk", "npc_speak_again", "describe_event", "history", "participants"};
  return actions;
}

}  // namespace ulana
