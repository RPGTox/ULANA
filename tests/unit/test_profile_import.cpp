// ImportJob: installing a checked archive - new id, a shipped
// id replaced, the user's own game replaced or kept beside, a failed swap undone, crash leftovers removed; never
// writes under games/ nor user/games/<id>.
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include "archive_test_support.hpp"
#include "core/games/profile_paths.hpp"

using namespace ulana;
using namespace archive_test;

namespace {
std::string norm(const std::filesystem::path& p) { return ascii_lower(WritePolicy::normalize(p).generic_string()); }
bool under(const std::filesystem::path& f, const std::string& prefix) { return norm(f).starts_with(norm(P(prefix)) + "/"); }
bool none_under(const std::vector<std::filesystem::path>& files, const std::string& prefix) {
  for (const auto& f : files)
    if (under(f, prefix)) return false;
  return true;
}
}  // namespace

TEST_CASE("a new game is installed in user/profiles/<id> and found by the registry", "[archive]") {
  Rig r;
  const std::string zip = make_zip({{"game.json", game_json_with("the_witcher_3", "The Witcher 3")},
                                    {"lore.txt", "The Continent."},
                                    {"prompts/main_group.txt", "witcher prompt"},
                                    {"voices/Geralt.wav", "RIFF"}});
  auto in = r.inspect(zip);
  REQUIRE(in.ok());
  auto res = install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Confirm);
  REQUIRE(res);
  REQUIRE(res->id == "the_witcher_3");
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/the_witcher_3/lore.txt")) == "The Continent.");
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/the_witcher_3/prompts/main_group.txt")) == "witcher prompt");
  REQUIRE_FALSE(r.fs.exists(P("D:/ulana/user/profiles/the_witcher_3/voices")));
  // game.json byte for byte (the id did not change).
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/the_witcher_3/game.json")) == game_json_with("the_witcher_3", "The Witcher 3"));
  auto reg = r.registry();
  REQUIRE(reg.find("the_witcher_3") != nullptr);
  REQUIRE(reg.find("the_witcher_3")->user_made);
  REQUIRE(none_under(r.fs.files(), "D:/ulana/user/temp"));
}

TEST_CASE("a shipped id replaces the shipped game for this user; user data and games/ untouched", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/ulana/user/games/bg3/config.ini"), "[Game]\n");
  r.fs.seed(P("D:/ulana/user/games/bg3/worlds/default/Astarion.json"), "{}");
  const std::string shipped = *r.fs.read_text(P("D:/ulana/games/bg3/game.json"));
  const std::string zip = make_zip(bg3_entries());
  auto in = r.inspect(zip);
  auto res = install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Confirm);
  REQUIRE(res);
  auto reg = r.registry();
  REQUIRE(reg.find("bg3")->replaces_shipped);
  REQUIRE(profile_dir(r.fs, r.root, "bg3") == P("D:/ulana/user/profiles/bg3"));
  REQUIRE(*r.fs.read_text(P("D:/ulana/games/bg3/game.json")) == shipped);
  REQUIRE(r.fs.exists(P("D:/ulana/user/games/bg3/config.ini")));
  REQUIRE(r.fs.exists(P("D:/ulana/user/games/bg3/worlds/default/Astarion.json")));
  // Imported again: replaces the previous import.
  auto again = bg3_entries();
  again[3].data = "Second version.";
  const std::string zip2 = make_zip(again);
  REQUIRE(install_profile_archive(r.fs, r.root, r.registry(), zip2, r.inspect(zip2), ImportChoice::Confirm));
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/bg3/lore.txt")) == "Second version.");
}

TEST_CASE("the user's own game: replace it, or keep both under a numbered id and name", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/ulana/user/profiles/mine/game.json"), game_json_with("mine", "Mine"));
  r.fs.seed(P("D:/ulana/user/profiles/mine/lore.txt"), "old lore");
  r.fs.seed(P("D:/ulana/user/games/mine/config.ini"), "x");
  const std::string zip = make_zip({{"game.json", game_json_with("mine", "Mine")}, {"lore.txt", "new lore"}});
  auto in = r.inspect(zip);
  REQUIRE(in.conflict == ProfileConflict::ReplacesOwn);
  REQUIRE_FALSE(install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Confirm));  // a choice is needed

  auto keep = install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::KeepBoth);
  REQUIRE(keep);
  REQUIRE(keep->id == "mine_2");
  REQUIRE(keep->display_name == "Mine (2)");
  const auto j = nlohmann::ordered_json::parse(*r.fs.read_text(P("D:/ulana/user/profiles/mine_2/game.json")));
  REQUIRE(j["id"] == "mine_2");
  REQUIRE(j["display_name"] == "Mine (2)");
  // Keys and their order kept.
  const auto src = nlohmann::ordered_json::parse(game_json_with("mine", "Mine"));
  std::vector<std::string> k1, k2;
  for (auto it = src.begin(); it != src.end(); ++it) k1.push_back(it.key());
  for (auto it = j.begin(); it != j.end(); ++it) k2.push_back(it.key());
  REQUIRE(k1 == k2);
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/mine/lore.txt")) == "old lore");

  auto rep = install_profile_archive(r.fs, r.root, r.registry(), zip, r.inspect(zip), ImportChoice::Replace);
  REQUIRE(rep);
  REQUIRE(rep->id == "mine");
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/mine/lore.txt")) == "new lore");
  REQUIRE(r.fs.exists(P("D:/ulana/user/games/mine/config.ini")));  // never touched
}

TEST_CASE("a derived id rewrites game.json's id", "[archive]") {
  Rig r;
  const std::string zip = make_zip({{"game.json", game_json_with("The Witcher 3!", "The Witcher 3")}});
  auto res = install_profile_archive(r.fs, r.root, r.registry(), zip, r.inspect(zip), ImportChoice::Confirm);
  REQUIRE(res);
  REQUIRE(res->id == "the_witcher_3");
  REQUIRE(nlohmann::json::parse(*r.fs.read_text(P("D:/ulana/user/profiles/the_witcher_3/game.json")))["id"] == "the_witcher_3");
  REQUIRE(r.registry().find("the_witcher_3") != nullptr);
}

TEST_CASE("a failed swap leaves the previous profile and nothing else behind", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/ulana/user/profiles/mine/game.json"), game_json_with("mine", "Mine"));
  r.fs.seed(P("D:/ulana/user/profiles/mine/lore.txt"), "old lore");
  const std::string zip = make_zip({{"game.json", game_json_with("mine", "Mine")}, {"lore.txt", "new lore"}});
  auto in = r.inspect(zip);
  r.fs.make_read_only(P("D:/ulana/user/profiles/mine"));  // the old folder cannot be moved aside (locked)
  auto res = install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Replace);
  REQUIRE_FALSE(res);
  REQUIRE(res.error().starts_with("Could not replace the game"));
  REQUIRE(*r.fs.read_text(P("D:/ulana/user/profiles/mine/lore.txt")) == "old lore");
  REQUIRE(r.registry().find("mine") != nullptr);
  REQUIRE(none_under(r.fs.files(), "D:/ulana/user/temp"));
}

TEST_CASE("a write failure while unpacking leaves nothing behind", "[archive]") {
  Rig r;
  const std::string zip = make_zip({{"game.json", game_json_with("mine", "Mine")}, {"lore.txt", "lore"}});
  auto in = r.inspect(zip);
  r.fs.make_read_only(P("D:/ulana/user/temp/import_1/mine/lore.txt"));
  REQUIRE_FALSE(install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Confirm));
  REQUIRE_FALSE(r.fs.exists(P("D:/ulana/user/profiles/mine")));
  REQUIRE(r.registry().find("mine") == nullptr);
}

TEST_CASE("leftovers of an interrupted import are removed at start", "[archive]") {
  Rig r;
  r.fs.seed(P("D:/ulana/user/temp/import_1/bg3/game.json"), "{}");
  r.fs.seed(P("D:/ulana/user/temp/import_7/previous/lore.txt"), "x");
  r.fs.seed(P("D:/ulana/user/temp/other/keep.txt"), "x");
  clean_import_leftovers(r.fs, r.root);
  REQUIRE_FALSE(r.fs.exists(P("D:/ulana/user/temp/import_1")));
  REQUIRE_FALSE(r.fs.exists(P("D:/ulana/user/temp/import_7")));
  REQUIRE(r.fs.exists(P("D:/ulana/user/temp/other/keep.txt")));
}

TEST_CASE("an import never writes under games/", "[archive]") {
  Rig r;
  const auto shipped_before = r.fs.files();
  const std::string zip = make_zip(bg3_entries());
  REQUIRE(install_profile_archive(r.fs, r.root, r.registry(), zip, r.inspect(zip), ImportChoice::Confirm));
  for (const auto& f : r.fs.files()) {
    if (under(f, "D:/ulana/games")) REQUIRE(std::find(shipped_before.begin(), shipped_before.end(), f) != shipped_before.end());
  }
}

// Importing an export of the real Skyrim profile (the biggest shipped one) is fast. "[.perf]".
#include <chrono>

TEST_CASE("import of the shipped Skyrim profile takes well under 3 s", "[.perf]") {
  Rig r;
  std::vector<zip::Entry> entries;
  const auto src = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / "skyrim_se";
  for (const auto& e : std::filesystem::recursive_directory_iterator(src))
    if (e.is_regular_file())
      entries.push_back({e.path().lexically_relative(src).generic_string(),
                         repo_file((std::filesystem::path("games/skyrim_se") / e.path().lexically_relative(src)).generic_string())});
  const std::string zip = make_zip(entries);
  const auto t0 = std::chrono::steady_clock::now();
  auto in = r.inspect(zip);
  REQUIRE(in.ok());
  REQUIRE(install_profile_archive(r.fs, r.root, r.registry(), zip, in, ImportChoice::Confirm));
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  WARN("skyrim_se import: " << ms << " ms, " << zip.size() << " bytes, " << in.characters << " characters");
  CHECK(ms < 3000);
}
