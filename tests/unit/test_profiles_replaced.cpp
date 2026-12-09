// A profile installed in
// user/profiles with a shipped game's id replaces the shipped one for this user; Generic's fallback folders stay
// the shipped ones.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/profile_paths.hpp"
#include "core/games/profile_registry.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
std::string shipped_json(const char* game) {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game / "game.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

struct Rig {
  FakeFileSystem fs;
  Root root{P("D:/r"), P("D:/r/user")};
  std::vector<std::string> problems;
  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r/user")}, true));
    fs.seed(P("D:/r/games/generic/game.json"), shipped_json("generic"));
    fs.seed(P("D:/r/games/bg3/game.json"), shipped_json("bg3"));
  }
  ProfileRegistry load() {
    problems.clear();
    return ProfileRegistry::load(fs, root.profiles_dir(), root.user_profiles_dir(), "windows", ulana_catalog(), {}, &problems);
  }
};
}  // namespace

TEST_CASE("an installed profile with a shipped id replaces the shipped one", "[profiles]") {
  Rig r;
  std::string mine = shipped_json("bg3");
  const auto at = mine.find("\"Baldur's Gate 3\"");
  REQUIRE(at != std::string::npos);
  mine.replace(at, std::string("\"Baldur's Gate 3\"").size(), "\"BG3 (shared)\"");
  r.fs.seed(P("D:/r/user/profiles/bg3/game.json"), mine);
  auto reg = r.load();
  REQUIRE(reg.all().size() == 2);  // generic + one bg3
  const GameProfile* p = reg.find("bg3");
  REQUIRE(p != nullptr);
  REQUIRE(p->display_name == "BG3 (shared)");
  REQUIRE(p->user_made);
  REQUIRE(p->replaces_shipped);
  REQUIRE(p->game_mod);  // the imported game.json's fields, the mod finds it by its id
  // Logged as information, not reported as a problem (the only problems: bg3's transport folder, no env here).
  for (const auto& pr : r.problems) REQUIRE(pr.find("skipped") == std::string::npos);
  // Its files are the installed ones; Generic's fallbacks stay shipped.
  REQUIRE(profile_dir(r.fs, r.root, "bg3") == P("D:/r/user/profiles/bg3"));
  REQUIRE(profile_dir(r.fs, r.root, "generic") == P("D:/r/games/generic"));
}

TEST_CASE("a replaced generic keeps the shipped folder for the fallbacks", "[profiles]") {
  Rig r;
  r.fs.seed(P("D:/r/user/profiles/generic/game.json"), shipped_json("generic"));
  auto reg = r.load();
  REQUIRE(reg.find("generic")->replaces_shipped);
  REQUIRE(profile_dir(r.fs, r.root, "generic") == P("D:/r/user/profiles/generic"));
  REQUIRE(r.root.profiles_dir() / "generic" == P("D:/r/games/generic"));  // what app_engine uses for fallbacks
}

TEST_CASE("a user profile with a new id is user made, not a replacement; shipped ones are neither", "[profiles]") {
  Rig r;
  std::string mine = shipped_json("generic");
  const auto at = mine.find("\"generic\"");
  REQUIRE(at != std::string::npos);
  mine.replace(at, std::string("\"generic\"").size(), "\"mine\"");
  r.fs.seed(P("D:/r/user/profiles/mine/game.json"), mine);
  auto reg = r.load();
  REQUIRE(reg.find("mine")->user_made);
  REQUIRE_FALSE(reg.find("mine")->replaces_shipped);
  REQUIRE_FALSE(reg.find("bg3")->user_made);
  REQUIRE_FALSE(reg.find("bg3")->replaces_shipped);
  REQUIRE(profile_dir(r.fs, r.root, "bg3") == P("D:/r/games/bg3"));
}

TEST_CASE("a broken installed profile does not hide the shipped one", "[profiles]") {
  Rig r;
  r.fs.seed(P("D:/r/user/profiles/bg3/game.json"), "{ not json");
  auto reg = r.load();
  REQUIRE(reg.find("bg3") != nullptr);
  REQUIRE_FALSE(reg.find("bg3")->replaces_shipped);
  REQUIRE_FALSE(r.problems.empty());
  REQUIRE(profile_dir(r.fs, r.root, "bg3") == P("D:/r/games/bg3"));  // the files follow the profile that was loaded
}
