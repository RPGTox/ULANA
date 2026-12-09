// per-game settings through the App (SettingDefinition.restart_required).
#include <catch2/catch_test_macros.hpp>

#include "core/app/app.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace std::chrono_literals;

namespace {
Catalog us2_catalog() {
  Catalog c;
  register_client_settings(c);
  c.set_section_description("Overlay", "Overlay elements.");
  c.add({.id = "font_size", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game, .type = SettingType::Int,
         .name = "Font size", .description = "Text size.", .default_value = std::int64_t{18}, .min = 10, .max = 48});
  c.add({.id = "overlay_enabled", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Bool, .name = "Overlay", .description = "Show it.", .default_value = true,
         .restart_required = true});
  return c;
}
PlatformCapabilities caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  return c;
}
struct Env {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  FakeTray tray;
  FakeSettingsWindow window;
  Catalog catalog = us2_catalog();
  Env() {
    fs.seed(P("D:/ulana/games/bg3/game.json"),
            R"({"format":1,"id":"bg3","display_name":"Baldur's Gate 3","default_settings":{"Overlay":{"font_size":24}}})");
    fs.seed(P("D:/ulana/games/skyrim_se/game.json"), R"({"format":1,"id":"skyrim_se","display_name":"Skyrim SE"})");
  }
  App make() {
    return App({.fs = fs, .clock = clock, .caps = caps(), .shell = shell, .timer = timer, .tray = &tray, .settings_window = &window},
               catalog);
  }
  std::string read(const char* p) { return fs.read_text(P(p)).value_or(std::string()); }
};
}  // namespace

TEST_CASE("first use of a game: config.ini from catalog defaults overridden by the profile") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.switch_game("bg3"));
  REQUIRE(app.game_settings().get_int("font_size") == 24);
  REQUIRE(e.read("D:/ulana/user/games/bg3/config.ini").find("font_size = 24\n") != std::string::npos);
  app.shutdown();
}

TEST_CASE("start from the settings of another game: copy, then independent") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.switch_game("bg3"));
  REQUIRE(app.game_settings().set("font_size", std::int64_t{30}));
  REQUIRE(app.switch_game("skyrim_se", std::string("bg3")));
  REQUIRE(app.game_settings().get_int("font_size") == 30);
  REQUIRE(app.game_settings().set("font_size", std::int64_t{12}));
  e.clock.advance(400ms);
  app.tick();
  REQUIRE(e.read("D:/ulana/user/games/bg3/config.ini").find("font_size = 30\n") != std::string::npos);
  REQUIRE(e.read("D:/ulana/user/games/skyrim_se/config.ini").find("font_size = 12\n") != std::string::npos);
  app.shutdown();
}

TEST_CASE("a change is saved within 1 s, only to its own game's file") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.switch_game("skyrim_se"));
  REQUIRE(app.switch_game("bg3"));
  const std::string skyrim_before = e.read("D:/ulana/user/games/skyrim_se/config.ini");
  REQUIRE(app.game_settings().set("font_size", std::int64_t{40}));
  REQUIRE(e.timer.next.has_value());
  REQUIRE(*e.timer.next - e.clock.now() <= 1000ms);
  e.clock.advance(300ms);
  app.tick();
  REQUIRE(e.read("D:/ulana/user/games/bg3/config.ini").find("font_size = 40\n") != std::string::npos);
  REQUIRE(e.read("D:/ulana/user/games/skyrim_se/config.ini") == skyrim_before);
  app.shutdown();
}

TEST_CASE("client settings go to app.ini, never to a config.ini") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.app_settings().set("ui_scale", 1.25));
  e.clock.advance(400ms);
  app.tick();
  REQUIRE(e.read("D:/ulana/user/app.ini").find("ui_scale = 1.25\n") != std::string::npos);
  REQUIRE(e.read("D:/ulana/user/games/generic/config.ini").find("ui_scale") == std::string::npos);
  app.shutdown();
}

TEST_CASE("restart-required settings are flagged once changed") {
  Env e;
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE_FALSE(app.restart_pending("overlay_enabled"));
  REQUIRE(app.game_settings().set("overlay_enabled", false));
  REQUIRE(app.restart_pending("overlay_enabled"));
  REQUIRE_FALSE(app.restart_pending("font_size"));
  app.shutdown();
}

TEST_CASE("selectable games: profiles plus folders with a config.ini") {
  Env e;
  e.fs.seed(P("D:/ulana/user/games/my_mod_game/config.ini"), "[Overlay]\nfont_size = 20\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  auto games = app.selectable_games();
  REQUIRE(games.size() == 4);
  REQUIRE(games[0].first == "generic");
  bool custom = false;
  for (const auto& g : games) custom = custom || g.first == "my_mod_game";
  REQUIRE(custom);
  app.shutdown();
}

TEST_CASE("a damaged config.ini is moved aside with a notification naming it") {
  Env e;
  e.clock.set_local({2026, 11, 19, 12, 0, 0, 0});
  e.fs.seed(P("D:/ulana/user/games/bg3/config.ini"), "this is not ini\n");
  App app = e.make();
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.switch_game("bg3"));
  REQUIRE(e.fs.exists(P("D:/ulana/user/games/bg3/config.corrupt-20261119-120000.ini")));
  REQUIRE_FALSE(app.window_notifications().empty());
  REQUIRE(app.window_notifications().back().text.find("config.corrupt-20261119-120000.ini") != std::string::npos);
  app.shutdown();
}
