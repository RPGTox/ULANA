#include "core/config/catalog.hpp"

#include <set>

#include "core/config/ini_codec.hpp"
#include "core/input/key_names.hpp"

namespace ulana {

void Catalog::add(SettingDefinition def) { defs_.push_back(std::move(def)); }

void Catalog::set_section_description(std::string section, std::string description) {
  section_descriptions_[std::move(section)] = std::move(description);
}

bool Catalog::set_recommended(std::string_view id, SettingValue value, std::string reason) {
  for (auto& d : defs_) {
    if (d.id == id) {
      d.recommended = std::move(value);
      d.recommended_reason = std::move(reason);
      return true;
    }
  }
  return false;
}

const SettingDefinition* Catalog::find(std::string_view id) const {
  for (const auto& d : defs_) {
    if (d.id == id) return &d;
  }
  return nullptr;
}

std::vector<const SettingDefinition*> Catalog::in_scope(Scope scope) const {
  std::vector<const SettingDefinition*> out;
  for (const auto& d : defs_) {
    if (d.scope == scope) out.push_back(&d);
  }
  return out;
}

std::vector<std::string> Catalog::sections(Scope scope) const {
  std::vector<std::string> out;
  for (const auto& d : defs_) {
    if (d.scope != scope) continue;
    bool seen = false;
    for (const auto& s : out) seen = seen || s == d.section;
    if (!seen) out.push_back(d.section);
  }
  return out;
}

std::string Catalog::section_description(std::string_view section) const {
  auto it = section_descriptions_.find(section);
  return it == section_descriptions_.end() ? std::string() : it->second;
}

std::vector<std::string> Catalog::validate() const {
  std::vector<std::string> problems;
  std::set<std::string> ids;
  std::map<std::string, Scope> section_scope;
  for (const auto& d : defs_) {
    if (!is_ini_key(d.id)) problems.push_back("invalid id '" + d.id + "'");
    if (!ids.insert(d.id).second) problems.push_back("duplicate id '" + d.id + "'");
    if (!is_ini_section_name(d.section)) problems.push_back(d.id + ": invalid section '" + d.section + "'");
    if (auto [it, inserted] = section_scope.emplace(d.section, d.scope); !inserted && it->second != d.scope)
      problems.push_back(d.id + ": section [" + d.section + "] mixes game and client scope");
    if (d.name.empty() || d.description.empty()) problems.push_back(d.id + ": name and description are required");
    if ((d.type == SettingType::Int || d.type == SettingType::Float) && d.min > d.max)
      problems.push_back(d.id + ": min > max");
    if (d.type == SettingType::Selection && d.options.empty()) problems.push_back(d.id + ": selection without options");
    if (auto p = check_setting_value(d, d.default_value); !p.empty()) problems.push_back(d.id + ": default invalid: " + p);
    if (d.recommended) {
      if (auto p = check_setting_value(d, *d.recommended); !p.empty()) problems.push_back(d.id + ": recommended invalid: " + p);
      if (d.recommended_reason.empty()) problems.push_back(d.id + ": recommended without a reason");
    }
  }
  return problems;
}

const Catalog& ulana_catalog() {
  static const Catalog catalog = [] {
    install_hotkey_validator();  // hotkey values are W3C key names
    Catalog c;
    register_game_settings(c);
    register_overlay_settings(c);
    register_hotkey_settings(c);
    register_client_settings(c);
    register_stt_settings(c);
    register_tts_settings(c);
    register_audio_settings(c);
    register_llm_settings(c);
    register_conversation_settings(c);
    register_memory_settings(c);
    register_manual_settings(c);
    register_game_mod_settings(c);
    register_recommended_values(c);
    return c;
  }();
  return catalog;
}

}  // namespace ulana
