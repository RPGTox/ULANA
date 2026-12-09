// Settings catalog: all SettingDefinitions, in display/file order. Built from the
// definition files of each area (core/config/definitions/*.cpp); each phase adds its own.
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/setting.hpp"

namespace ulana {

class Catalog {
 public:
  void add(SettingDefinition def);
  void set_section_description(std::string section, std::string description);
  // Gives an existing definition its recommended value (false when the id is unknown).
  bool set_recommended(std::string_view id, SettingValue value, std::string reason);

  const SettingDefinition* find(std::string_view id) const;
  const std::vector<SettingDefinition>& all() const { return defs_; }
  std::vector<const SettingDefinition*> in_scope(Scope scope) const;
  // Sections of a scope in first-appearance order.
  std::vector<std::string> sections(Scope scope) const;
  std::string section_description(std::string_view section) const;

  // Definition problems (empty when valid). Checked by unit tests, never shown to users.
  std::vector<std::string> validate() const;

 private:
  std::vector<SettingDefinition> defs_;
  std::map<std::string, std::string, std::less<>> section_descriptions_;
};

// The full ULANA catalog (all definition files registered so far).
const Catalog& ulana_catalog();

// Definition files (one per area).
void register_game_settings(Catalog& c);
void register_overlay_settings(Catalog& c);
void register_hotkey_settings(Catalog& c);
void register_client_settings(Catalog& c);
void register_tts_settings(Catalog& c);
void register_stt_settings(Catalog& c);
void register_audio_settings(Catalog& c);
void register_llm_settings(Catalog& c);
void register_conversation_settings(Catalog& c);
void register_memory_settings(Catalog& c);
void register_game_mod_settings(Catalog& c);  // Pause / key blocking a game mod applies
void register_manual_settings(Catalog& c);
void register_recommended_values(Catalog& c);  // last: needs every definition

}  // namespace ulana
