// Game profile fields for names and ids: game_name, world_name, id_rule, player_shares_id.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>

#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/profile_registry.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
std::optional<std::string> env(std::string_view name) {
  if (name == "LOCALAPPDATA") return std::string("C:/Users/me/AppData/Local");
  return std::nullopt;
}
ProfileRegistry load_one(const std::string& json, std::vector<std::string>* problems = nullptr) {
  FakeFileSystem fs;
  fs.seed(P("D:/r/games/x/game.json"), json);
  return ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", ulana_catalog(), env, problems);
}
}  // namespace

TEST_CASE("the shipped profiles carry the name and id fields") {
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
  REQUIRE(reg.find("bg3")->game_name == "Baldur's Gate 3");
  REQUIRE(reg.find("bg3")->id_rule.keep_after_last == "_");
  REQUIRE_FALSE(reg.find("bg3")->player_shares_id);
  REQUIRE(reg.find("skyrim_se")->player_shares_id);
  REQUIRE(reg.find("skyrim_se")->id_rule.compare_last == 6);
  REQUIRE(reg.find("skyrim_se")->id_rule.partial_lengths == std::vector<std::size_t>{5, 4, 3});
  REQUIRE(reg.find("bg3")->id_rule.compare_last == 0);
  REQUIRE_FALSE(reg.find("generic")->world_name.empty());
  for (const char* id : {"generic", "bg3", "skyrim_se"}) REQUIRE(reg.find(id)->hotkeys.at("history") == "AltGr+KeyH");
}

TEST_CASE("game_name defaults to the display name; the name and id fields are optional") {
  auto reg = load_one(R"({"format": 1, "id": "x", "display_name": "Some Game"})");
  REQUIRE(reg.find("x")->game_name == "Some Game");
  REQUIRE(reg.find("x")->world_name.empty());
  REQUIRE(reg.find("x")->id_rule.keep_after_last.empty());
  REQUIRE_FALSE(reg.find("x")->player_shares_id);
}

TEST_CASE("wrong name and id field types make the profile invalid with a reason") {
  for (const char* bad : {R"({"format": 1, "id": "x", "display_name": "X", "game_name": 3})",
                          R"({"format": 1, "id": "x", "display_name": "X", "id_rule": "after _"})",
                          R"({"format": 1, "id": "x", "display_name": "X", "id_rule": {"compare_last": "6"}})",
                          R"({"format": 1, "id": "x", "display_name": "X", "id_rule": {"partial_lengths": [5, 0]}})",
                          R"({"format": 1, "id": "x", "display_name": "X", "player_shares_id": "yes"})"}) {
    INFO(bad);
    std::vector<std::string> problems;
    auto reg = load_one(bad, &problems);
    REQUIRE(reg.find("x") == nullptr);
    REQUIRE_FALSE(problems.empty());
  }
}

TEST_CASE("world_name of the shipped games; an older setting_sentence gives its world") {
  FakeFileSystem fs;
  for (const char* g : {"bg3", "skyrim_se", "generic"}) {
    std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / g / "game.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    fs.seed(P("D:/r/games") / g / "game.json", ss.str());
  }
  auto reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", ulana_catalog(), {}, nullptr);
  REQUIRE(reg.find("bg3")->world_name == "the Forgotten Realms, on the Sword Coast of Faer\xC3\xBBn");
  REQUIRE(reg.find("skyrim_se")->world_name == "Skyrim, the northern province of Tamriel");
  REQUIRE(reg.find("generic")->world_name == "the world of the game");
  fs.seed(P("D:/r/games/old/game.json"),
          R"({"format":1,"id":"old","display_name":"Old","setting_sentence":"The story takes place in Old Land."})");
  reg = ProfileRegistry::load(fs, P("D:/r/games"), P("D:/r/user/profiles"), "windows", ulana_catalog(), {}, nullptr);
  REQUIRE(reg.find("old")->world_name == "Old Land");
}
