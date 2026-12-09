// Settings view model (OS-free): tabs, order, advanced/hidden, search
// (SettingDefinition.tab, SettingDefinition.advanced, SettingDefinition.hidden).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <tuple>

#include "core/clock.hpp"
#include "core/config/settings_store.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "test_support.hpp"
#include "ui/settings_view_model.hpp"

using namespace ulana;

namespace {
Catalog vm_catalog() {
  Catalog c;
  c.add({.id = "hk", .section = "Hotkeys", .tab = Tab::Hotkeys, .scope = Scope::Game, .type = SettingType::String,
         .name = "Speak key", .description = "Opens the text box.", .default_value = std::string("KeyV")});
  c.add({.id = "scale", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game, .type = SettingType::Float,
         .name = "Overlay scale", .description = "Size of the overlay.", .default_value = 1.0, .min = 0.5, .max = 3});
  c.add({.id = "deep", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game, .type = SettingType::Bool,
         .name = "Deep option", .description = "For experts.", .default_value = false, .advanced = true});
  c.add({.id = "mode", .section = "Game", .tab = Tab::Game, .scope = Scope::Game, .type = SettingType::String,
         .name = "Mode", .description = "Game mode.", .default_value = std::string("")});
  c.add({.id = "last", .section = "Client", .tab = Tab::Other, .scope = Scope::Client, .type = SettingType::String,
         .name = "Last", .description = "Internal.", .default_value = std::string(""), .hidden = true});
  c.add({.id = "level", .section = "Client", .tab = Tab::Other, .scope = Scope::Client, .type = SettingType::String,
         .name = "Log detail", .description = "How much is logged.", .default_value = std::string("info")});
  return c;
}

struct Stores {
  FakeFileSystem fs;
  FakeClock clock;
  Catalog catalog = vm_catalog();
  SettingsStore game{fs, clock, catalog, Scope::Game, P("D:/r/g.ini"), "g"};
  SettingsStore client{fs, clock, catalog, Scope::Client, P("D:/r/a.ini"), "a"};
  Stores() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    game.load();
    client.load();
  }
};
}  // namespace

TEST_CASE("tabs appear only with settings, in their fixed order; the Actions and Prompts pages always") {
  Stores s;
  ui::SettingsViewModel vm(s.catalog);
  auto tabs = vm.build(s.game, s.client, {});
  REQUIRE(tabs.size() == 6);
  REQUIRE(tabs[0].tab == Tab::Game);
  REQUIRE(tabs[1].tab == Tab::Actions);  // before Prompts, its own page
  REQUIRE(tabs[1].rows.empty());
  REQUIRE(tabs[2].tab == Tab::Prompts);  // no setting rows: its own page
  REQUIRE(tabs[2].rows.empty());
  REQUIRE(tabs[3].tab == Tab::Overlay);  // ... Audio, Overlay, Hotkeys, Other
  REQUIRE(tabs[4].tab == Tab::Hotkeys);
  REQUIRE(tabs[5].tab == Tab::Other);
  // A search lists only matching settings: no empty Actions or Prompts page.
  for (const auto& t : vm.build(s.game, s.client, {"overlay", false})) {
    REQUIRE(t.tab != Tab::Prompts);
    REQUIRE(t.tab != Tab::Actions);
  }
}

TEST_CASE("hidden settings never show; advanced only on request") {
  Stores s;
  ui::SettingsViewModel vm(s.catalog);
  auto tabs = vm.build(s.game, s.client, {});
  for (const auto& t : tabs) {
    for (const auto& r : t.rows) {
      REQUIRE(r.def->id != "last");
      REQUIRE(r.def->id != "deep");
    }
  }
  auto adv = vm.build(s.game, s.client, {.search = "", .show_advanced = true});
  bool deep = false;
  for (const auto& t : adv) {
    for (const auto& r : t.rows) deep = deep || r.def->id == "deep";
  }
  REQUIRE(deep);
}

TEST_CASE("search filters by name, id or description, case-insensitive") {
  Stores s;
  ui::SettingsViewModel vm(s.catalog);
  auto tabs = vm.build(s.game, s.client, {.search = "SIZE", .show_advanced = false});
  REQUIRE(tabs.size() == 1);
  REQUIRE(tabs[0].rows.size() == 1);
  REQUIRE(tabs[0].rows[0].def->id == "scale");
  REQUIRE(vm.build(s.game, s.client, {.search = "hk"}).size() == 1);
  REQUIRE(vm.build(s.game, s.client, {.search = "nothing matches"}).empty());
}

TEST_CASE("rows carry value, default state and scope") {
  Stores s;
  REQUIRE(s.game.set("scale", 2.0));
  ui::SettingsViewModel vm(s.catalog);
  auto tabs = vm.build(s.game, s.client, {.search = "scale"});
  const auto& row = tabs[0].rows[0];
  REQUIRE(std::get<double>(row.value) == 2.0);
  REQUIRE_FALSE(row.is_default);
  REQUIRE(row.scope == Scope::Game);
  REQUIRE(ui::SettingsViewModel::tooltip(*row.def).find("Default: 1.0") != std::string::npos);
}

TEST_CASE("LLM tab: a Conversation LLM and a Summary LLM section; summary fields only when turned on") {
  FakeFileSystem fs;
  FakeClock clock;
  fs.set_write_policy(WritePolicy({P("D:/r")}, true));
  const Catalog& catalog = ulana_catalog();
  SettingsStore game{fs, clock, catalog, Scope::Game, P("D:/r/g.ini"), "g"};
  SettingsStore client{fs, clock, catalog, Scope::Client, P("D:/r/a.ini"), "a"};
  game.load();
  client.load();
  ui::SettingsViewModel vm(catalog);
  auto llm_rows = [&] {
    for (const auto& t : vm.build(game, client, {"", true}))
      if (t.tab == Tab::LLM) return t.rows;
    return std::vector<ui::SettingRow>{};
  };
  auto groups_and_ids = [](const std::vector<ui::SettingRow>& rows) {
    std::vector<std::string> groups, ids;
    for (const auto& r : rows) {
      if (groups.empty() || groups.back() != r.def->group) groups.push_back(r.def->group);
      ids.push_back(r.def->id);
    }
    return std::make_pair(groups, ids);
  };
  auto [groups, ids] = groups_and_ids(llm_rows());
  REQUIRE(groups == std::vector<std::string>{"Conversation LLM", "Summary LLM"});
  REQUIRE(std::find(ids.begin(), ids.end(), "summary_llm_enabled") != ids.end());
  REQUIRE(std::find(ids.begin(), ids.end(), "summary_llm_url") == ids.end());  // off: not shown
  game.set("summary_llm_enabled", true);
  std::tie(groups, ids) = groups_and_ids(llm_rows());
  REQUIRE(std::find(ids.begin(), ids.end(), "summary_llm_url") != ids.end());
  REQUIRE(std::find(ids.begin(), ids.end(), "summary_llm_model") != ids.end());
  REQUIRE(std::find(ids.begin(), ids.end(), "summary_llm_params") != ids.end());
  REQUIRE(groups == std::vector<std::string>{"Conversation LLM", "Summary LLM"});
}

TEST_CASE("a threshold shows only with its mode (shown_if_value)") {
  FakeFileSystem fs;
  FakeClock clock;
  const Catalog& cat = ulana_catalog();
  SettingsStore game{fs, clock, cat, Scope::Game, P("D:/r/g.ini"), "g"};
  SettingsStore client{fs, clock, cat, Scope::Client, P("D:/r/a.ini"), "a"};
  const ui::SettingsViewModel model(cat);
  auto shown = [&](const char* id) {
    for (const auto& t : model.build(game, client, {"", true}))
      for (const auto& r : t.rows)
        if (r.def->id == id) return true;
    return false;
  };
  REQUIRE(shown("max_memory_tokens"));
  REQUIRE_FALSE(shown("memory_end_tokens"));
  REQUIRE(game.set("memory_limit_mode", std::string("end_conversation")));
  REQUIRE_FALSE(shown("max_memory_tokens"));
  REQUIRE(shown("memory_end_tokens"));
}
