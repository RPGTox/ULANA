// Game profiles (every GameProfile field).
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/profile_registry.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
Catalog cat() {
  Catalog c;
  c.add({.id = "font_size", .section = "Overlay", .tab = Tab::Overlay, .scope = Scope::Game,
         .type = SettingType::Int, .name = "Font size", .description = "d", .default_value = std::int64_t{18},
         .min = 10, .max = 48});
  c.add({.id = "log_level", .section = "Client", .tab = Tab::Other, .scope = Scope::Client,
         .type = SettingType::String, .name = "l", .description = "d", .default_value = std::string("info")});
  return c;
}

std::optional<std::string> env(std::string_view name) {
  static const std::map<std::string, std::string, std::less<>> vars{{"LOCALAPPDATA", "C:/Users/me/AppData/Local"}};
  auto it = vars.find(name);
  if (it == vars.end()) return std::nullopt;
  return it->second;
}

const char* kBg3 = R"({
  "format": 1, "id": "bg3", "display_name": "Baldur's Gate 3",
  "window": { "windows": { "exe": ["bg3.exe", "bg3_dx11.exe"] },
              "linux": { "exe": ["bg3.exe"], "class": "steam_app_1086940" } },
  "text_input_mode": "key_capture",
  "hotkeys": { "speak": "KeyV", "npc_speak_again": "KeyB", "describe_event": "Shift+KeyV" },
  "keys_left_to_mod": ["npc_speak_again"],
  "transport_folders": { "windows": ["${LOCALAPPDATA}/Larian Studios/Baldur's Gate 3/Script Extender"] },
  "default_settings": { "Overlay": { "font_size": 22 } },
  "some_future_key": true
})";
}  // namespace

TEST_CASE("valid profile, platform 'windows'") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/games/bg3/game.json"), kBg3);
  fs.seed(P("D:/r/games/generic/game.json"), R"({"format":1,"id":"generic","display_name":"Generic"})");
  std::vector<std::string> problems;
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", cat(), env, &problems);
  REQUIRE(problems.empty());
  REQUIRE(reg.all().size() == 2);
  const GameProfile* bg3 = reg.find("bg3");
  REQUIRE(bg3);
  REQUIRE(bg3->display_name == "Baldur's Gate 3");
  REQUIRE(bg3->window.has_value());
  REQUIRE(bg3->window->exe.size() == 2);
  REQUIRE_FALSE(bg3->window->window_class.has_value());
  REQUIRE(bg3->text_input_mode == TextInputMode::KeyCapture);
  REQUIRE(bg3->hotkeys.at("speak") == "KeyV");
  REQUIRE(bg3->keys_left_to_mod.contains("npc_speak_again"));
  REQUIRE(bg3->transport_folders.size() == 1);
  // stored as the profile's own text for platform "windows", whatever the host is
  REQUIRE(to_utf8(bg3->transport_folders[0]) == "C:/Users/me/AppData/Local/Larian Studios/Baldur's Gate 3/Script Extender");
  REQUIRE(bg3->default_settings.at("font_size") == "22");
  const GameProfile* gen = reg.find("generic");
  REQUIRE(gen);
  REQUIRE_FALSE(gen->window.has_value());
  REQUIRE(gen->text_input_mode == TextInputMode::KeyCapture);
}

TEST_CASE("platform 'linux' takes the linux rule and no windows transport folders") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/games/bg3/game.json"), kBg3);
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "linux", cat(), env, nullptr);
  const GameProfile* bg3 = reg.find("bg3");
  REQUIRE(bg3);
  REQUIRE(bg3->window->window_class.value() == "steam_app_1086940");
  REQUIRE(bg3->transport_folders.empty());
}

TEST_CASE("invalid profiles are skipped with a reason") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/games/a/game.json"), "{ not json");
  fs.seed(P("D:/r/games/b/game.json"), R"({"format":1,"id":"other","display_name":"B"})");   // id != folder
  fs.seed(P("D:/r/games/c/game.json"), R"({"format":2,"id":"c","display_name":"C"})");       // format
  fs.seed(P("D:/r/games/d/game.json"), R"({"format":1,"id":"d","display_name":"D","default_settings":{"Overlay":{"nope":1}}})");
  fs.seed(P("D:/r/games/e/game.json"), R"({"format":1,"id":"e","display_name":"E","default_settings":{"Client":{"log_level":"x"}}})");
  fs.seed(P("D:/r/games/f/game.json"), R"({"format":1,"id":"f","display_name":"F","text_input_mode":"telepathy"})");
  fs.seed(P("D:/r/games/g/game.json"), R"({"format":1,"id":"g","display_name":"G","keys_left_to_mod":["fly"]})");
  fs.seed(P("D:/r/games/ok/game.json"), R"({"format":1,"id":"ok","display_name":"OK"})");
  std::vector<std::string> problems;
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", cat(), env, &problems);
  REQUIRE(reg.all().size() == 1);
  REQUIRE(reg.find("ok"));
  REQUIRE(problems.size() == 7);
}

TEST_CASE("unknown environment variable drops that transport folder with a problem") {
  FakeFileSystem fs;
  fs.seed(P("D:/r/games/x/game.json"),
          R"({"format":1,"id":"x","display_name":"X","transport_folders":{"windows":["${NOPE}/dir","C:/fixed/dir"]}})");
  std::vector<std::string> problems;
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", cat(), env, &problems);
  REQUIRE(reg.find("x"));
  REQUIRE(reg.find("x")->transport_folders.size() == 1);
  REQUIRE(problems.size() == 1);
}

TEST_CASE("the shipped profiles in games/ are valid") {
  FakeFileSystem fs;
  for (const char* id : {"generic", "bg3", "skyrim_se"}) {
    std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / id / "game.json", std::ios::binary);
    REQUIRE(in.good());
    std::stringstream ss;
    ss << in.rdbuf();
    fs.seed(P("D:/r/games") / id / "game.json", ss.str());
  }
  std::vector<std::string> problems;
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", ulana_catalog(), env, &problems);
  REQUIRE(problems.empty());
  REQUIRE(reg.all().size() == 3);
  REQUIRE(reg.find("bg3")->window->exe.size() == 2);
  REQUIRE(reg.find("bg3")->transport_folders.size() == 1);
  REQUIRE(reg.find("skyrim_se")->window->exe[0] == "SkyrimSE.exe");
  REQUIRE_FALSE(reg.find("generic")->window.has_value());
  auto linux_reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "linux", ulana_catalog(), env, nullptr);
  REQUIRE(linux_reg.find("bg3")->window->window_class.value() == "steam_app_1086940");
}

TEST_CASE("no games folder: empty registry, no crash") {
  FakeFileSystem fs;
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", cat(), env, nullptr);
  REQUIRE(reg.all().empty());
}
