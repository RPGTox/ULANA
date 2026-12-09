// Actions tab: every action of the active game (Generic's built-ins, the profile's, the user's),
// each with a checkbox that turns it on or off for this game (the active_actions setting), its keyword, where it can
// be used and its description. The prompt text of each action is edited in the Prompts tab.
#pragma once

#include <string>
#include <vector>

#include "core/app/app.hpp"
#include "core/engine/actions.hpp"

namespace ulana::ui {

class ActionsTabView {
 public:
  explicit ActionsTabView(App& app) : app_(app) {}
  void draw();

 private:
  void load_game();

  App& app_;
  std::string game_;
  std::vector<engine::Action> actions_;
};

}  // namespace ulana::ui
