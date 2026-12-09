#include "core/engine/context_filter.hpp"

#include "core/games/mod_settings.hpp"
#include "core/text.hpp"

namespace ulana::engine {

bool ContextFilter::keep(const ContextBlock& b, bool is_player) const {
  if (!active) return true;
  if (!declared.contains(b.key)) return false;
  return !(is_player ? off_player : off_npcs).contains(b.key);
}

bool ContextFilter::keep_world(const ContextBlock& b) const {
  if (!active || !is_world_variable_key(b.key)) return true;
  return declared_world.contains(b.key) && !off_world.contains(b.key);
}

bool is_world_variable_key(std::string_view key) { return key == "location" || key == "time" || key == "weather"; }

ContextFilter ContextFilter::from(const nlohmann::json& capabilities, std::string_view off_player, std::string_view off_npcs,
                                  std::string_view off_world) {
  ContextFilter f;
  if (!capabilities.is_object() || !capabilities.contains("context")) return f;
  const auto& c = capabilities["context"];
  f.active = c.is_object() || (c.is_boolean() && c.get<bool>());
  if (!f.active) return f;
  for (const auto& k : parse_mod_context_keys(capabilities)) f.declared.insert(k.key);
  f.off_player = key_list(off_player);
  f.off_npcs = key_list(off_npcs);
  for (const auto& k : parse_mod_world_context_keys(capabilities)) f.declared_world.insert(k.key);
  f.off_world = key_list(off_world);
  return f;
}

std::set<std::string> key_list(std::string_view text) {
  std::set<std::string> out;
  std::size_t start = 0;
  while (start <= text.size()) {
    const auto comma = text.find(',', start);
    const auto part = trim(text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
    if (!part.empty()) out.insert(std::string(part));
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return out;
}

}  // namespace ulana::engine
