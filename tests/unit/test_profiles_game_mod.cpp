// "game_mod" in game.json and its manual-mode defaults.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>

#include "core/app/app.hpp"
#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/profile_registry.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
std::optional<GameProfile> parse(const std::string& text, std::string* problem = nullptr, const char* folder = "x") {
  return parse_game_profile(text, folder, "windows", ulana_catalog(), {}, nullptr, problem);
}
PlatformCapabilities caps() {
  PlatformCapabilities c;
  c.global_keys = c.key_capture = c.overlay_over_window = c.window_tracking = c.tray = true;
  c.path_case_insensitive = true;
  c.platform_key = "windows";
  c.os_description = "test";
  return c;
}
std::string shipped(const char* id) {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / id / "game.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
}  // namespace

TEST_CASE("game_mod is parsed; absent means false; must be a boolean") {
  REQUIRE(parse(R"({"format":1,"id":"x","display_name":"X","game_mod":true})")->game_mod);
  REQUIRE_FALSE(parse(R"({"format":1,"id":"x","display_name":"X"})")->game_mod);
  std::string problem;
  REQUIRE_FALSE(parse(R"({"format":1,"id":"x","display_name":"X","game_mod":"yes"})", &problem));
  REQUIRE(problem.find("game_mod") != std::string::npos);
}

TEST_CASE("shipped profiles: BG3 and Skyrim have a game mod, Generic has none") {
  for (const char* id : {"bg3", "skyrim_se", "generic"}) {
    std::string problem;
    auto p = parse(shipped(id), &problem, id);
    INFO(id << ": " << problem);
    REQUIRE(p);
    REQUIRE(p->game_mod == (std::string(id) != "generic"));
  }
}

TEST_CASE("a game with a game mod defaults the manual-mode extras to off; its default_settings still win") {
  FakeFileSystem fs;
  FakeClock clock;
  FakeShell shell;
  FakeWakeTimer timer;
  fs.seed(P("D:/ulana/games/modded/game.json"), R"({"format":1,"id":"modded","display_name":"Modded","game_mod":true})");
  fs.seed(P("D:/ulana/games/custom/game.json"),
          R"({"format":1,"id":"custom","display_name":"Custom","game_mod":true,
              "default_settings":{"Conversation":{"manual_show_switching":true}}})");
  App app({.fs = fs, .clock = clock, .caps = caps(), .shell = shell, .timer = timer});
  REQUIRE(app.start(P("D:/ulana")).ok);
  REQUIRE(app.game_settings().get_bool("manual_create_characters"));  // generic: no game mod
  REQUIRE(app.game_settings().get_bool("manual_show_switching"));
  REQUIRE(app.switch_game("modded"));
  REQUIRE_FALSE(app.game_settings().get_bool("manual_create_characters"));
  REQUIRE_FALSE(app.game_settings().get_bool("manual_show_switching"));
  REQUIRE(app.switch_game("custom"));
  REQUIRE_FALSE(app.game_settings().get_bool("manual_create_characters"));
  REQUIRE(app.game_settings().get_bool("manual_show_switching"));
  app.shutdown();
}
