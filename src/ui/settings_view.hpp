// Settings window content (ImGui only, no window or renderer): game selector, search, tabs and
// widgets generated from the catalog.
#pragma once

#include <optional>

#include "ui/models_view.hpp"
#include "core/config/recommended.hpp"
#include <string>

#include "core/app/app.hpp"
#include "ui/settings_view_model.hpp"
#include "ui/audio_tab_view.hpp"
#include "ui/llm_tab_view.hpp"
#include "ui/actions_tab_view.hpp"
#include "ui/game_mod_tab_view.hpp"
#include "ui/prompts_tab_view.hpp"
#include "ui/stt_tab_view.hpp"
#include "ui/tts_tab_view.hpp"
#include "ui/wordmark.hpp"

namespace ulana::ui {

class SettingsView {
 public:
  explicit SettingsView(App& app);

  // Draws a full-size ImGui window filling `width` x `height` (the OS window's client area).
  void draw(float width, float height);

 private:
  void draw_top_bar();
  void draw_new_game_popup();
  void draw_remove_game_popup();
  void draw_export_game_popup();
  void draw_import_game_popup();
  // Opens the import window, checking `path` at once when it is not empty (a dropped file).
  void open_import_window(const std::string& path);
  void draw_recommended_buttons();
  void draw_start_screen();
  void draw_window_notifications();
  void draw_row(const SettingRow& row);
  void draw_tab_extras(Tab tab);
  // Controls that belong under one group's heading (LLM tab: each connection's server, key, test).
  void draw_group_extras(Tab tab, const std::string& group);
  bool set_value(const SettingRow& row, SettingValue value);
  SettingsStore& store_for(const SettingRow& row);

  App& app_;
  SettingsViewModel model_;
  std::string search_;
  std::string last_error_;
  // "New game...".
  NewGame new_game_;
  std::string new_source_;  // whose settings the new game starts from
  std::string new_error_;
  std::string remove_error_;
  // Export / import.
  std::string export_result_, export_error_;
  std::string import_path_, import_error_;
  std::vector<RecommendedChange> recommended_;  // The list shown in the confirmation
  std::size_t prompt_overrides_ = 0;
  TtsTabView tts_tab_;
  SttTabView stt_tab_;
  LlmTabView llm_tab_;
  PromptsTabView prompts_tab_;
  ActionsTabView actions_tab_;
  GameModTabView game_mod_tab_;
  AudioTabView audio_tab_;
  Wordmark wordmark_;
  ModelsView start_models_{app_};  // start screen
  bool start_checked_ = false;
  std::vector<models::Role> start_roles_;  // the kinds listed while the start screen is open
  std::optional<Tab> select_tab_;
};

}  // namespace ulana::ui
