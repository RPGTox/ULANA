// Mod settings: settings of a game's
// mod, declared in its game.json, shown in ULANA's Game Mod tab, stored in that game's config.ini ([GameMod]
// mod.<id>) and sent to the mod in welcome / settings_changed. Never exported with the profile's settings.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace ulana {

struct ModSetting {
  enum class Type { Bool, Int, Float, Choice, Text, Key, Folder, File };
  std::string id;  // [a-z0-9_]{1,40}
  Type type = Type::Bool;
  std::string label, description;
  nlohmann::json default_value;  // of the type
  std::optional<double> min, max, step;
  std::vector<std::string> options;  // Choice only
  std::string pattern;               // File only: the files the browser shows ("*.esp;*.esm"); empty = every file
};

// Parses game.json "mod_settings". Invalid entries are skipped, each with a problem naming the id ("<id>: why").
std::vector<ModSetting> parse_mod_settings(const nlohmann::json& list, std::vector<std::string>* problems);

const char* mod_setting_type_name(ModSetting::Type t);

// Text in config.ini -> the typed value for the mod; nullopt when the text does not fit the setting.
std::optional<nlohmann::json> mod_value_from_text(const ModSetting& s, const std::string& text);
// A typed value -> its text in config.ini.
std::string mod_value_text(const nlohmann::json& v);

// An event kind the mod reports (hello.capabilities.events): a name, or {kind, description, react}.
struct ModEvent {
  std::string kind;
  std::string description;  // shown in the Game Mod tab
  bool react = false;       // the mod suggests the participants react to it
};
std::vector<ModEvent> parse_mod_events(const nlohmann::json& events);

// A kind of character context the mod can send (hello.capabilities.context.characters): a key, or {key, description}.
struct ModContextKey {
  std::string key;
  std::string description;  // shown in the Game Mod tab
};
// From the hello capabilities; the first of a duplicate key counts. Empty for "context": true.
std::vector<ModContextKey> parse_mod_context_keys(const nlohmann::json& capabilities);
// The world context the mod can send (hello.capabilities.context.world), in the same forms: only the keys that fill
// prompt variables count (location, time, weather). A key without a description gets ULANA's.
std::vector<ModContextKey> parse_mod_world_context_keys(const nlohmann::json& capabilities);

}  // namespace ulana
