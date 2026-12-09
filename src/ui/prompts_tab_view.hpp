// Prompts tab: every prompt part grouped, marked default
// or edited; for the selected part its description, its variables (click to insert at the cursor), a
// multi-line editor with unknown variables listed, Save / Revert / Reset to default; and a read-only
// preview of the selected part alone, its variables filled with sample values (unsaved edits included).
// Saving writes the user override file: the next prompt uses it,
// no restart.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/app/app.hpp"
#include "core/characters/character.hpp"
#include "core/engine/actions.hpp"
#include "core/prompts/prompt_parts.hpp"

namespace ulana::ui {

class PromptsTabView {
 public:
  explicit PromptsTabView(App& app) : app_(app) {}
  void draw();
  // The prompt files changed outside the tab ("Apply recommended prompts"): texts, "(edited)" marks and the
  // editor are read again at the next draw (before, the fields kept the old text).
  void reload() { parts_.reset(); }

 private:
  void load_game();  // parts, characters and actions of the active game
  void select(const std::string& id);
  void draw_list(float width);
  void draw_editor();
  void draw_preview();
  bool edited_unsaved() const { return buffer_ != saved_; }
  // "Edited" = the user's file differs from the shipped text (a copy of the default is not an edit).
  // Cached: refreshed when the game loads and after Save / Reset, never per frame.
  void refresh_edited(const std::string& id);
  bool is_edited(const std::string& id) const;

  App& app_;
  std::string game_;
  std::unique_ptr<prompts::PromptParts> parts_;
  std::vector<engine::Action> actions_;
  std::vector<characters::CharacterRow> rows_;
  std::string selected_;
  std::string buffer_, saved_;  // editor text; the text as saved
  int cursor_ = 0;
  bool has_preview_ = true;  // false for action parts
  bool preview_dirty_ = true;
  std::string preview_;
  std::string status_;
  std::map<std::string, bool> edited_;
};

}  // namespace ulana::ui
