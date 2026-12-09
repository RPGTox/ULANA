// Which context blocks reach the prompt. A connected game mod declares the character context keys it can send; the
// player switches each one off or on, separately for the player character and for NPCs. Likewise for the world
// keys that fill prompt variables (location, time, weather): declared by the mod, switched by the player; other
// world blocks are always kept. Without a connected mod (manual mode, the scenario runner), every block is kept; a
// connected mod that declared no key has every character block, and every location, time and weather block,
// dropped.
#pragma once

#include <set>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "core/engine/requests.hpp"

namespace ulana::engine {

struct ContextFilter {
  bool active = false;
  std::set<std::string> declared;
  std::set<std::string> off_player;
  std::set<std::string> off_npcs;
  std::set<std::string> declared_world;
  std::set<std::string> off_world;

  // `is_player`: the block's character is the player character now.
  bool keep(const ContextBlock& b, bool is_player) const;
  bool keep_world(const ContextBlock& b) const;

  // From a mod's hello capabilities and the three settings (keys separated by commas).
  static ContextFilter from(const nlohmann::json& capabilities, std::string_view off_player, std::string_view off_npcs,
                            std::string_view off_world);
};

// The world keys that fill prompt variables, and so go through the filter.
bool is_world_variable_key(std::string_view key);

// "a, b,c" -> {"a", "b", "c"}.
std::set<std::string> key_list(std::string_view text);

}  // namespace ulana::engine
