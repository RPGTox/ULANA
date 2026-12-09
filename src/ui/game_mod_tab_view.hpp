// Game Mod tab (the mod has no in-game menu): the game's mod is
// configured in ULANA. One switch per event kind the mod declared (tracked_events), two per character context kind
// (the player character, NPCs) and the mod's own settings from its game.json (mod_settings); changes reach a
// connected mod at once (settings_changed).
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/app/app.hpp"

namespace ulana::ui {

class GameModTabView {
 public:
  explicit GameModTabView(App& app) : app_(app) {}
  void draw();

 private:
  void draw_setting(const ModSetting& s);
  void draw_character_context(const std::vector<ModContextKey>& keys);
  void draw_world_context(const std::vector<ModContextKey>& keys);
  App& app_;
  std::map<std::string, std::string> text_;  // text fields being edited
  std::set<std::string> editing_;            // ids whose field has the keyboard (else it shows the stored value)
};

}  // namespace ulana::ui
