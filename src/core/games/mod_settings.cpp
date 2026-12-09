#include "core/games/mod_settings.hpp"

#include <algorithm>
#include <set>

#include "core/text.hpp"

namespace ulana {

namespace {
bool valid_id(const std::string& id) {
  if (id.empty() || id.size() > 40) return false;
  return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}
std::optional<ModSetting::Type> type_from(const std::string& t) {
  if (t == "bool") return ModSetting::Type::Bool;
  if (t == "int") return ModSetting::Type::Int;
  if (t == "float") return ModSetting::Type::Float;
  if (t == "choice") return ModSetting::Type::Choice;
  if (t == "text") return ModSetting::Type::Text;
  if (t == "key") return ModSetting::Type::Key;
  if (t == "folder") return ModSetting::Type::Folder;
  if (t == "file") return ModSetting::Type::File;
  return std::nullopt;
}
bool in_range(const ModSetting& s, double v) { return (!s.min || v >= *s.min) && (!s.max || v <= *s.max); }
}  // namespace

const char* mod_setting_type_name(ModSetting::Type t) {
  switch (t) {
    case ModSetting::Type::Bool: return "bool";
    case ModSetting::Type::Int: return "int";
    case ModSetting::Type::Float: return "float";
    case ModSetting::Type::Choice: return "choice";
    case ModSetting::Type::Text: return "text";
    case ModSetting::Type::Key: return "key";
    case ModSetting::Type::Folder: return "folder";
    case ModSetting::Type::File: return "file";
  }
  return "?";
}

std::vector<ModSetting> parse_mod_settings(const nlohmann::json& list, std::vector<std::string>* problems) {
  std::vector<ModSetting> out;
  const auto bad = [&](const std::string& id, const std::string& why) {
    if (problems) problems->push_back((id.empty() ? std::string("(no id)") : id) + ": " + why);
  };
  if (!list.is_array()) {
    bad("mod_settings", "must be a list");
    return out;
  }
  std::set<std::string> seen;
  for (const auto& e : list) {
    if (!e.is_object()) {
      bad("", "an entry is not an object");
      continue;
    }
    ModSetting s;
    s.id = e.value("id", std::string());
    if (!valid_id(s.id)) {
      bad(s.id, "the id must be 1 to 40 of a-z, 0-9, _");
      continue;
    }
    if (seen.contains(s.id)) {
      bad(s.id, "the id is used twice");
      continue;
    }
    const auto t = type_from(e.value("type", std::string()));
    if (!t) {
      bad(s.id, "the type must be bool, int, float, choice, text, key, folder or file");
      continue;
    }
    s.type = *t;
    s.label = e.value("label", std::string());
    s.description = e.value("description", std::string());
    if (trim(s.label).empty() || trim(s.description).empty()) {
      bad(s.id, "label and description are required");
      continue;
    }
    for (const char* k : {"min", "max", "step"}) {
      if (!e.contains(k)) continue;
      if (!e[k].is_number()) {
        bad(s.id, std::string(k) + " must be a number");
        goto next;
      }
      (std::string(k) == "min" ? s.min : std::string(k) == "max" ? s.max : s.step) = e[k].get<double>();
    }
    if (e.contains("pattern")) {
      if (s.type != ModSetting::Type::File || !e["pattern"].is_string()) {
        bad(s.id, "pattern is a text, for a file only");
        continue;
      }
      s.pattern = std::string(trim(e["pattern"].get<std::string>()));
    }
    if (s.type == ModSetting::Type::Choice) {
      if (!e.contains("options") || !e["options"].is_array() || e["options"].empty() || e["options"].size() > 50) {
        bad(s.id, "a choice needs 1 to 50 options");
        continue;
      }
      for (const auto& o : e["options"]) {
        if (!o.is_string()) {
          bad(s.id, "options must be strings");
          goto next;
        }
        s.options.push_back(o.get<std::string>());
      }
    }
    if (!e.contains("default")) {
      bad(s.id, "a default is required");
      continue;
    }
    {
      const auto& d = e["default"];
      bool ok = false;
      switch (s.type) {
        case ModSetting::Type::Bool: ok = d.is_boolean(); break;
        case ModSetting::Type::Int: ok = d.is_number_integer() && in_range(s, d.get<double>()); break;
        case ModSetting::Type::Float: ok = d.is_number() && in_range(s, d.get<double>()); break;
        case ModSetting::Type::Choice:
          ok = d.is_string() && std::find(s.options.begin(), s.options.end(), d.get<std::string>()) != s.options.end();
          break;
        case ModSetting::Type::Text:
        case ModSetting::Type::Key:
        case ModSetting::Type::Folder:
        case ModSetting::Type::File: ok = d.is_string(); break;
      }
      if (!ok) {
        bad(s.id, "the default does not fit its type, range or options");
        continue;
      }
      s.default_value = s.type == ModSetting::Type::Float ? nlohmann::json(d.get<double>()) : d;
      // A game mod's keys are not assigned until the player chooses them (Game Mod tab), whatever the mod
      // declares: no default can clash with the game's keys or ULANA's.
      if (s.type == ModSetting::Type::Key) s.default_value = std::string();
    }
    seen.insert(s.id);
    out.push_back(std::move(s));
  next:;
  }
  return out;
}

std::optional<nlohmann::json> mod_value_from_text(const ModSetting& s, const std::string& text) {
  const std::string t(trim(text));
  try {
    switch (s.type) {
      case ModSetting::Type::Bool:
        if (t == "true") return nlohmann::json(true);
        if (t == "false") return nlohmann::json(false);
        return std::nullopt;
      case ModSetting::Type::Int: {
        std::size_t used = 0;
        const long long v = std::stoll(t, &used);
        if (used != t.size() || !in_range(s, double(v))) return std::nullopt;
        return nlohmann::json(v);
      }
      case ModSetting::Type::Float: {
        std::size_t used = 0;
        const double v = std::stod(t, &used);
        if (used != t.size() || !in_range(s, v)) return std::nullopt;
        return nlohmann::json(v);
      }
      case ModSetting::Type::Choice:
        if (std::find(s.options.begin(), s.options.end(), t) == s.options.end()) return std::nullopt;
        return nlohmann::json(t);
      case ModSetting::Type::Text:
      case ModSetting::Type::Key:
      case ModSetting::Type::Folder:
      case ModSetting::Type::File: return nlohmann::json(text);
    }
  } catch (...) {
  }
  return std::nullopt;
}

std::string mod_value_text(const nlohmann::json& v) {
  if (v.is_string()) return v.get<std::string>();
  if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
  return v.dump();
}

std::vector<ModEvent> parse_mod_events(const nlohmann::json& events) {
  std::vector<ModEvent> out;
  if (!events.is_array()) return out;
  for (const auto& e : events) {
    ModEvent m;
    if (e.is_string()) {
      m.kind = e.get<std::string>();
    } else if (e.is_object() && e.contains("kind") && e["kind"].is_string()) {
      m.kind = e["kind"].get<std::string>();
      if (e.contains("description") && e["description"].is_string()) m.description = e["description"].get<std::string>();
      if (e.contains("react") && e["react"].is_boolean()) m.react = e["react"].get<bool>();
    }
    if (m.kind.empty()) continue;
    bool seen = false;
    for (const auto& o : out) seen = seen || o.kind == m.kind;
    if (!seen) out.push_back(std::move(m));
  }
  return out;
}

namespace {
std::vector<ModContextKey> context_keys(const nlohmann::json& capabilities, const char* list) {
  std::vector<ModContextKey> out;
  if (!capabilities.is_object() || !capabilities.contains("context")) return out;
  const auto& c = capabilities["context"];
  if (!c.is_object() || !c.contains(list) || !c[list].is_array()) return out;
  for (const auto& e : c[list]) {
    ModContextKey k;
    if (e.is_string()) {
      k.key = e.get<std::string>();
    } else if (e.is_object() && e.contains("key") && e["key"].is_string()) {
      k.key = e["key"].get<std::string>();
      if (e.contains("description") && e["description"].is_string()) k.description = e["description"].get<std::string>();
    }
    if (k.key.empty()) continue;
    bool seen = false;
    for (const auto& o : out) seen = seen || o.key == k.key;
    if (!seen) out.push_back(std::move(k));
  }
  return out;
}
}  // namespace

std::vector<ModContextKey> parse_mod_context_keys(const nlohmann::json& capabilities) {
  return context_keys(capabilities, "characters");
}

std::vector<ModContextKey> parse_mod_world_context_keys(const nlohmann::json& capabilities) {
  static const std::vector<std::pair<std::string, std::string>> kWorld = {
      {"location", "Where the player is."},
      {"time", "The hour in the game."},
      {"weather", "The weather around the player."}};
  std::vector<ModContextKey> out;
  for (auto& k : context_keys(capabilities, "world")) {
    const auto known = std::find_if(kWorld.begin(), kWorld.end(), [&](const auto& w) { return w.first == k.key; });
    if (known == kWorld.end()) continue;
    if (k.description.empty()) k.description = known->second;
    out.push_back(std::move(k));
  }
  return out;
}

}  // namespace ulana
