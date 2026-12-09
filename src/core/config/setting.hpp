// SettingDefinition: ULANA's own settings catalog entries,
// defined in C++ under core/config/definitions/. No Mantella compatibility.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ulana {

// Voice: a voice name of the active game (combo of the voice library, free text allowed).
// Device: an audio device display name, empty = the system default.
enum class SettingType { Bool, Int, Float, String, Selection, Path, Hotkey, Voice, Device };
enum class Scope { Game, Client };
// Tab order is the display order of the settings window.
enum class Tab { Game, Conversation, LLM, Language, Prompts, STT, TTS, Vision, Other, Overlay, Hotkeys, Audio, Actions, GameMod };

std::string_view tab_name(Tab t);

using SettingValue = std::variant<bool, std::int64_t, double, std::string>;

struct SettingDefinition {
  std::string id;
  std::string section;
  std::string group;  // heading inside its tab (display only; the INI section stays `section`)
  std::string shown_if;  // id of a bool setting (same scope): the row is shown only while it is on
  std::string shown_if_value;  // with shown_if naming a selection: shown only while it has this value
  Tab tab = Tab::Other;
  Scope scope = Scope::Game;
  SettingType type = SettingType::String;
  std::string name;
  std::string description;
  SettingValue default_value;
  double min = 0;
  double max = 0;
  double step = 0;  // > 0: the slider moves by this step and always lands on a multiple of it
  std::vector<std::string> options;
  bool advanced = false;
  bool hidden = false;
  bool restart_required = false;
  // Validated value applied by "Apply recommended settings"; settings
  // without one are never changed by it. Set by register_recommended_values (definitions/recommended.cpp).
  std::optional<SettingValue> recommended;
  std::string recommended_reason;
};

// True when `v` holds the variant alternative that `type` uses.
bool value_matches_type(SettingType type, const SettingValue& v);

// Validates a typed value against the definition (range, options, hotkey syntax). Empty = valid.
std::string check_setting_value(const SettingDefinition& def, const SettingValue& v);

// Text in config.ini -> typed value; nullopt (with `why`) when invalid.
std::optional<SettingValue> parse_setting_value(const SettingDefinition& def, std::string_view text,
                                                std::string* why = nullptr);
// Typed value -> text in config.ini (floats always carry a '.', bools are true/false).
std::string format_setting_value(const SettingDefinition& def, const SettingValue& v);

// "Allowed: 0.5 to 3.0. Default: 1.0" (+ ". Needs a restart.") for the config.ini comment block.
std::string describe_allowed(const SettingDefinition& def);

// Hotkey syntax is checked by the input module (core/input/key_names) once it registers itself;
// until then every hotkey text is accepted.
void set_hotkey_validator(std::function<bool(std::string_view)> validator);

}  // namespace ulana
