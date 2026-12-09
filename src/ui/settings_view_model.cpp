#include "ui/settings_view_model.hpp"

#include "core/text.hpp"

namespace ulana::ui {

namespace {
bool matches(const SettingDefinition& d, const std::string& needle) {
  if (needle.empty()) return true;
  return ascii_lower(d.name).find(needle) != std::string::npos || d.id.find(needle) != std::string::npos ||
         ascii_lower(d.description).find(needle) != std::string::npos;
}
}  // namespace

std::vector<SettingsTab> SettingsViewModel::build(const SettingsStore& game, const SettingsStore& client,
                                                  const SettingsFilter& filter) const {
  const std::string needle = ascii_lower(trim(filter.search));
  std::vector<SettingsTab> tabs;
  // The LLM tab right of the Prompts tab; Audio, Overlay, Hotkeys, Other last.
  // The Actions tab before the Prompts tab.
  static constexpr Tab kOrder[] = {Tab::Game, Tab::Conversation, Tab::Language, Tab::Actions, Tab::Prompts, Tab::LLM,  Tab::STT,
                                   Tab::TTS,  Tab::Vision,       Tab::Audio,    Tab::Overlay, Tab::Hotkeys, Tab::Other,
                                   Tab::GameMod};  // After Other
  for (const Tab t : kOrder) {
    SettingsTab tab{t, std::string(tab_name(t)), {}};
    for (const auto& d : catalog_.all()) {
      if (d.tab != tab.tab || d.hidden) continue;
      if (d.advanced && !filter.show_advanced) continue;
      if (!matches(d, needle)) continue;
      const SettingsStore& store = d.scope == Scope::Game ? game : client;
      if (!d.shown_if.empty()) {
        const bool shown = d.shown_if_value.empty() ? store.get_bool(d.shown_if) : store.get_string(d.shown_if) == d.shown_if_value;
        if (!shown) continue;
      }
      SettingRow row;
      row.def = &d;
      row.value = store.get(d.id);
      row.default_value = store.default_of(d.id);
      row.is_default = row.value == row.default_value;
      row.scope = d.scope;
      tab.rows.push_back(std::move(row));
    }
    // The Prompts and Actions tabs have their own page and no setting rows: shown unless a search is on.
    const bool own_page = tab.tab == Tab::Prompts || tab.tab == Tab::Actions || (tab.tab == Tab::GameMod && filter.show_game_mod);
    if (!tab.rows.empty() || (own_page && needle.empty())) tabs.push_back(std::move(tab));
  }
  return tabs;
}

std::string SettingsViewModel::tooltip(const SettingDefinition& def) {
  return def.description + "\n\n" + describe_allowed(def);
}

}  // namespace ulana::ui
