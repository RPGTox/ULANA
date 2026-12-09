// "New game...": a game profile made in ULANA, in user/profiles/<id>/game.json, loaded with
// the shipped ones (a user profile with a shipped id replaces it), Generic's prompts and actions until the
// user adds their own; voices are never read from a profile.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include "core/app/app.hpp"
#include "core/config/catalog.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/games/new_game.hpp"
#include "core/games/profile_paths.hpp"
#include "core/platform/fakes.hpp"
#include "test_support.hpp"

using namespace ulana;

namespace {
std::string generic_json() {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / "generic" / "game.json", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

struct Rig {
  FakeFileSystem fs;
  Root root{P("D:/r"), P("D:/r/user")};
  Rig() {
    fs.set_write_policy(WritePolicy({P("D:/r/user")}, true));
    fs.seed(P("D:/r/games/generic/game.json"), generic_json());
  }
  ProfileRegistry load() {
    return ProfileRegistry::load(fs, root.profiles_dir(), root.user_profiles_dir(), "windows", ulana_catalog(), {}, nullptr);
  }
};
}  // namespace

TEST_CASE("a game's id comes from its name") {
  REQUIRE(game_id_from_name("The Witcher 3") == "the_witcher_3");
  REQUIRE(game_id_from_name("  \xC3\x89lden Ring!  ") == "elden_ring");  // Élden Ring!
  REQUIRE(game_id_from_name("***") == "game");
}

TEST_CASE("a new game is saved in user/profiles and loaded with the shipped ones, without a game mod") {
  Rig r;
  auto reg = r.load();
  auto id = create_user_game(r.fs, r.root, reg, {"The Witcher 3", ""});
  REQUIRE(id);
  REQUIRE(*id == "the_witcher_3");
  REQUIRE(r.fs.exists(P("D:/r/user/profiles/the_witcher_3/game.json")));
  reg = r.load();
  const GameProfile* p = reg.find("the_witcher_3");
  REQUIRE(p != nullptr);
  REQUIRE(p->display_name == "The Witcher 3");
  REQUIRE(p->game_name == "The Witcher 3");
  REQUIRE(p->world_name == "the world of The Witcher 3");
  REQUIRE(p->user_made);
  REQUIRE_FALSE(p->game_mod);
  REQUIRE(p->voices.default_male == reg.find("generic")->voices.default_male);  // Generic's voices and hotkeys
  // Its files: its own folder.
  REQUIRE(profile_dir(r.fs, r.root, "the_witcher_3") == P("D:/r/user/profiles/the_witcher_3"));
  REQUIRE(profile_dir(r.fs, r.root, "generic") == P("D:/r/games/generic"));
}

TEST_CASE("a new game: its own names; refusals; a free id") {
  Rig r;
  auto reg = r.load();
  REQUIRE_FALSE(create_user_game(r.fs, r.root, reg, {"   ", ""}));
  REQUIRE(create_user_game(r.fs, r.root, reg, {"generic", ""}).error().find("already called") != std::string::npos);
  auto id = create_user_game(r.fs, r.root, reg, {"Mine", "a dark world"});
  REQUIRE(id);
  reg = r.load();
  REQUIRE(reg.find("mine")->game_name == "Mine");  // one name: the selector's and the model's
  REQUIRE(reg.find("mine")->world_name == "a dark world");
  REQUIRE(create_user_game(r.fs, r.root, reg, {"MINE", ""}).error().find("already called") != std::string::npos);
  // A settings folder already uses the id: the next one is taken.
  r.fs.seed(P("D:/r/user/games/other/config.ini"), "");
  REQUIRE(*create_user_game(r.fs, r.root, reg, {"Other", ""}) == "other_2");
}

TEST_CASE("a user profile with a shipped game's id replaces it") {
  Rig r;
  r.fs.seed(P("D:/r/user/profiles/generic/game.json"), generic_json());
  std::vector<std::string> problems;
  auto reg = ProfileRegistry::load(r.fs, r.root.profiles_dir(), r.root.user_profiles_dir(), "windows", ulana_catalog(), {},
                                   &problems);
  REQUIRE(reg.all().size() == 1);
  REQUIRE(reg.find("generic")->user_made);
  REQUIRE(reg.find("generic")->replaces_shipped);
  REQUIRE(problems.empty());
}

// Removing an import that replaced a shipped game keeps what ULANA has for the game.
TEST_CASE("removing a replacement keeps user/games/<id>; the shipped game is found again", "[profiles]") {
  Rig r;
  r.fs.seed(P("D:/r/user/profiles/generic/game.json"), generic_json());
  r.fs.seed(P("D:/r/user/profiles/generic/lore.txt"), "imported lore");
  for (const char* f : {"config.ini", "worlds/default/Lydia.json", "character_overrides/manual.csv", "voices/designed/A.wav"})
    r.fs.seed(P("D:/r/user/games/generic") / f, "x");
  auto reg = r.load();
  REQUIRE(reg.find("generic")->replaces_shipped);
  REQUIRE(remove_user_game(r.fs, r.root, reg, "generic").empty());
  REQUIRE_FALSE(r.fs.exists(P("D:/r/user/profiles/generic")));
  for (const char* f : {"config.ini", "worlds/default/Lydia.json", "character_overrides/manual.csv", "voices/designed/A.wav"})
    REQUIRE(r.fs.exists(P("D:/r/user/games/generic") / f));
  reg = r.load();
  REQUIRE(reg.find("generic") != nullptr);
  REQUIRE_FALSE(reg.find("generic")->user_made);
  REQUIRE(profile_dir(r.fs, r.root, "generic") == P("D:/r/games/generic"));
}

TEST_CASE("removing a game made in ULANA still removes both folders; shipped games are refused", "[profiles]") {
  Rig r;
  auto reg = r.load();
  REQUIRE(*create_user_game(r.fs, r.root, reg, {"Mine", ""}) == "mine");
  r.fs.seed(P("D:/r/user/games/mine/config.ini"), "x");
  reg = r.load();
  REQUIRE(remove_user_game(r.fs, r.root, reg, "mine").empty());
  REQUIRE_FALSE(r.fs.exists(P("D:/r/user/profiles/mine")));
  REQUIRE_FALSE(r.fs.exists(P("D:/r/user/games/mine")));
  REQUIRE_FALSE(remove_user_game(r.fs, r.root, r.load(), "generic").empty());
}

TEST_CASE("unique_game_id skips every used id", "[profiles]") {
  Rig r;
  auto reg = r.load();
  REQUIRE(unique_game_id(r.fs, r.root, reg, "fresh") == "fresh");
  REQUIRE(unique_game_id(r.fs, r.root, reg, "generic") == "generic_2");
  r.fs.seed(P("D:/r/user/profiles/x/game.json"), "{}");
  r.fs.seed(P("D:/r/user/games/x_2/config.ini"), "");
  REQUIRE(unique_game_id(r.fs, r.root, reg, "x") == "x_3");
}
