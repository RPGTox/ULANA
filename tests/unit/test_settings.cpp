// Catalog validation and settings stores (SettingDefinition.*, GameSettings.*, the config.ini format).
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/clock.hpp"
#include "core/config/catalog.hpp"
#include "core/config/settings_store.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
Catalog test_catalog() {
  Catalog c;
  c.set_section_description("Overlay", "Overlay elements drawn over the game window.");
  c.add({.id = "overlay_scale", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Float, .name = "Overlay scale", .description = "Size of every overlay element.",
         .default_value = 1.0, .min = 0.5, .max = 3.0});
  c.add({.id = "font_size", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Int, .name = "Font size", .description = "Text size.",
         .default_value = std::int64_t{18}, .min = 10, .max = 48});
  c.add({.id = "overlay_theme", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Selection, .name = "Theme", .description = "Colours.",
         .default_value = std::string("dark"), .options = {"dark", "light", "classic"}});
  c.add({.id = "overlay_enabled", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Bool, .name = "Overlay", .description = "Show the overlay.",
         .default_value = true, .restart_required = true});
  c.add({.id = "target_exe", .section = "Game", .tab = Tab::Game, .scope = Scope::Game,
         .type = SettingType::String, .name = "Target", .description = "Remembered window.",
         .default_value = std::string("")});
  c.add({.id = "log_level", .section = "Client", .tab = Tab::Other, .scope = Scope::Client,
         .type = SettingType::Selection, .name = "Log level", .description = "Detail.",
         .default_value = std::string("info"), .options = {"trace", "debug", "info", "warn", "error"}});
  return c;
}

struct Fixture {
  FakeFileSystem fs;
  FakeClock clock;
  Catalog catalog = test_catalog();
  Fixture() {
    fs.set_write_policy(WritePolicy({P("D:/r")}, true));
    clock.set_local({2026, 11, 19, 10, 0, 0, 0});
  }
  SettingsStore game_store() {
    return SettingsStore(fs, clock, catalog, Scope::Game, P("D:/r/user/games/bg3/config.ini"), "ULANA settings for bg3.");
  }
};
}  // namespace

TEST_CASE("catalog validation catches definition mistakes") {
  Catalog ok = test_catalog();
  REQUIRE(ok.validate().empty());

  Catalog dup = test_catalog();
  dup.add({.id = "font_size", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
           .type = SettingType::Int, .name = "x", .description = "x", .default_value = std::int64_t{1}, .min = 0, .max = 2});
  REQUIRE_FALSE(dup.validate().empty());

  Catalog range;
  range.add({.id = "a", .section = "S", .tab = Tab::Other, .scope = Scope::Game, .type = SettingType::Int,
             .name = "a", .description = "a", .default_value = std::int64_t{99}, .min = 0, .max = 10});
  REQUIRE_FALSE(range.validate().empty());

  Catalog option;
  option.add({.id = "b", .section = "S", .tab = Tab::Other, .scope = Scope::Game, .type = SettingType::Selection,
              .name = "b", .description = "b", .default_value = std::string("zzz"), .options = {"x", "y"}});
  REQUIRE_FALSE(option.validate().empty());

  Catalog badid;
  badid.add({.id = "Bad-Id", .section = "S", .tab = Tab::Other, .scope = Scope::Game, .type = SettingType::Bool,
             .name = "c", .description = "c", .default_value = false});
  REQUIRE_FALSE(badid.validate().empty());

  Catalog wrongtype;
  wrongtype.add({.id = "d", .section = "S", .tab = Tab::Other, .scope = Scope::Game, .type = SettingType::Bool,
                 .name = "d", .description = "d", .default_value = std::string("true")});
  REQUIRE_FALSE(wrongtype.validate().empty());
}

TEST_CASE("value parsing and formatting per type") {
  Catalog c = test_catalog();
  const auto& scale = *c.find("overlay_scale");
  REQUIRE(std::get<double>(*parse_setting_value(scale, "2.25")) == 2.25);
  REQUIRE_FALSE(parse_setting_value(scale, "9.0"));     // out of range
  REQUIRE_FALSE(parse_setting_value(scale, "1,5"));     // decimal separator is '.'
  REQUIRE(format_setting_value(scale, 1.0) == "1.0");
  REQUIRE(format_setting_value(scale, 2.25) == "2.25");
  const auto& en = *c.find("overlay_enabled");
  REQUIRE(std::get<bool>(*parse_setting_value(en, "TRUE")));
  REQUIRE_FALSE(std::get<bool>(*parse_setting_value(en, "false")));
  REQUIRE_FALSE(parse_setting_value(en, "yes"));
  REQUIRE(format_setting_value(en, true) == "true");
  const auto& theme = *c.find("overlay_theme");
  REQUIRE_FALSE(parse_setting_value(theme, "neon"));
  const auto& fs = *c.find("font_size");
  REQUIRE(std::get<std::int64_t>(*parse_setting_value(fs, "20")) == 20);
  REQUIRE_FALSE(parse_setting_value(fs, "20.5"));
}

TEST_CASE("missing file: created with defaults (profile defaults first) and saved at once") {
  Fixture f;
  auto store = f.game_store();
  auto rep = store.load({{"font_size", "24"}});
  REQUIRE(rep.created);
  REQUIRE(store.get_int("font_size") == 24);
  REQUIRE(store.get_float("overlay_scale") == 1.0);
  auto text = f.fs.read_text(P("D:/r/user/games/bg3/config.ini"));
  REQUIRE(text);
  REQUIRE(text->find("font_size = 24\n") != std::string::npos);
  REQUIRE(text->find("\r") == std::string::npos);          // LF only
  REQUIRE(text->find("log_level") == std::string::npos);   // client scope never in config.ini
  REQUIRE(text->rfind("; ULANA settings for bg3.", 0) == 0);
}

TEST_CASE("missing keys take defaults; invalid values fall back and are reported") {
  Fixture f;
  f.fs.seed(P("D:/r/user/games/bg3/config.ini"), "[Overlay]\noverlay_scale = 99\nfont_size = 20\n");
  auto store = f.game_store();
  auto rep = store.load({});
  REQUIRE_FALSE(rep.created);
  REQUIRE_FALSE(rep.quarantined);
  REQUIRE(store.get_int("font_size") == 20);
  REQUIRE(store.get_float("overlay_scale") == 1.0);
  REQUIRE(rep.invalid_values.size() == 1);
  REQUIRE_FALSE(store.dirty());
}

TEST_CASE("unknown keys and sections survive load + save") {
  Fixture f;
  f.fs.seed(P("D:/r/user/games/bg3/config.ini"),
            "[Overlay]\nfont_size = 20\nfuture_option = 42\n[Future]\nthing = \"a\\tb\"\n");
  auto store = f.game_store();
  auto rep = store.load({});
  REQUIRE(rep.unknown_keys.size() == 2);
  REQUIRE(store.set("font_size", std::int64_t{22}));
  REQUIRE(store.save());
  auto text = f.fs.read_text(P("D:/r/user/games/bg3/config.ini")).value();
  REQUIRE(text.find("; Kept: not known to this ULANA version\nfuture_option = 42\n") != std::string::npos);
  REQUIRE(text.find("[Future]\nthing = \"a\\tb\"\n") != std::string::npos);
  REQUIRE(text.find("font_size = 22\n") != std::string::npos);

  // and a second round trip keeps them again
  auto again = f.game_store();
  auto rep2 = again.load({});
  REQUIRE(rep2.unknown_keys.size() == 2);
  REQUIRE(again.get_int("font_size") == 22);
}

TEST_CASE("corrupt file is quarantined, never overwritten, defaults used") {
  Fixture f;
  f.fs.seed(P("D:/r/user/games/bg3/config.ini"), std::string("[Overlay]\nfont_size = \0\n", 24));
  auto store = f.game_store();
  auto rep = store.load({});
  REQUIRE(rep.quarantined);
  REQUIRE(to_utf8(rep.quarantined_to) == ts("D:/r/user/games/bg3/config.corrupt-20261119-100000.ini"));
  REQUIRE(f.fs.exists(rep.quarantined_to));
  REQUIRE(store.get_int("font_size") == 18);
  REQUIRE(f.fs.exists(P("D:/r/user/games/bg3/config.ini")));  // fresh defaults written
}

TEST_CASE("set validates, marks dirty, notifies subscribers") {
  Fixture f;
  auto store = f.game_store();
  store.load({});
  std::string changed;
  store.subscribe([&](std::string_view id) { changed = std::string(id); });
  std::string err;
  REQUIRE_FALSE(store.set("font_size", std::int64_t{500}, &err));
  REQUIRE_FALSE(err.empty());
  REQUIRE_FALSE(store.dirty());
  REQUIRE(store.set("overlay_theme", std::string("light")));
  REQUIRE(store.dirty());
  REQUIRE(changed == "overlay_theme");
  REQUIRE(store.save());
  REQUIRE_FALSE(store.dirty());
  REQUIRE_FALSE(store.set("log_level", std::string("info")));  // other scope
  REQUIRE_FALSE(store.set("nope", true));
}

TEST_CASE("reset restores the default") {
  Fixture f;
  auto store = f.game_store();
  store.load({});
  REQUIRE(store.set("font_size", std::int64_t{30}));
  store.reset("font_size");
  REQUIRE(store.get_int("font_size") == 18);
}

TEST_CASE("external edits are merged before saving") {
  Fixture f;
  auto store = f.game_store();
  store.load({});
  // the user edits another key in a text editor while ULANA runs
  auto text = f.fs.read_text(P("D:/r/user/games/bg3/config.ini")).value();
  auto pos = text.find("overlay_scale = 1.0");
  REQUIRE(pos != std::string::npos);
  text.replace(pos, std::string("overlay_scale = 1.0").size(), "overlay_scale = 2.0\nextra_key = 1");
  REQUIRE(f.fs.write_atomic(P("D:/r/user/games/bg3/config.ini"), text, "editor"));
  // then changes font_size in the settings window
  REQUIRE(store.set("font_size", std::int64_t{26}));
  auto res = store.save();
  REQUIRE(res);
  REQUIRE(store.get_float("overlay_scale") == 2.0);
  REQUIRE(store.get_int("font_size") == 26);
  auto saved = f.fs.read_text(P("D:/r/user/games/bg3/config.ini")).value();
  REQUIRE(saved.find("overlay_scale = 2.0\n") != std::string::npos);
  REQUIRE(saved.find("font_size = 26\n") != std::string::npos);
  REQUIRE(saved.find("extra_key = 1\n") != std::string::npos);
}

TEST_CASE("written file has one comment block per setting") {
  Fixture f;
  auto store = f.game_store();
  store.load({});
  auto text = f.fs.read_text(P("D:/r/user/games/bg3/config.ini")).value();
  REQUIRE(text.find("[Overlay]\n; Overlay elements drawn over the game window.\n") != std::string::npos);
  REQUIRE(text.find("; Overlay scale\n;   Size of every overlay element.\n;   Allowed: 0.5 to 3.0. Default: 1.0\noverlay_scale = 1.0\n") != std::string::npos);
  REQUIRE(text.find(";   Allowed: dark, light, classic. Default: dark\n") != std::string::npos);
  REQUIRE(text.find(";   Allowed: true, false. Default: true. Needs a restart.\n") != std::string::npos);
}
