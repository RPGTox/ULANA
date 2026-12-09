// Settings view model (OS-free, no ImGui): which tabs and rows the settings window shows, built
// from the catalog and the two stores.
#pragma once

#include <string>
#include <vector>

#include "core/config/catalog.hpp"
#include "core/config/settings_store.hpp"

namespace ulana::ui {

struct SettingRow {
  const SettingDefinition* def = nullptr;
  SettingValue value;
  SettingValue default_value;
  bool is_default = true;
  Scope scope = Scope::Game;
};

struct SettingsTab {
  Tab tab = Tab::Other;
  std::string name;
  std::vector<SettingRow> rows;
};

struct SettingsFilter {
  std::string search;
  bool show_advanced = false;
  bool show_game_mod = false;  // The active game has mod settings or a mod declared events
};

class SettingsViewModel {
 public:
  explicit SettingsViewModel(const Catalog& catalog) : catalog_(catalog) {}

  // Tabs in their fixed order; a tab without visible rows is left out.
  std::vector<SettingsTab> build(const SettingsStore& game, const SettingsStore& client, const SettingsFilter& filter) const;

  // Tooltip text: description + allowed values and default.
  static std::string tooltip(const SettingDefinition& def);

 private:
  const Catalog& catalog_;
};

}  // namespace ulana::ui
