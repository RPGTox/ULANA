// Lore.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

#include "core/characters/lore.hpp"
#include "core/fs/fake_filesystem.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::characters;

namespace {
Lore::Sources sources() {
  return {P("D:/r/games/bg3/lore.txt"), P("D:/r/user/games/bg3/lore.txt"),
          {P("D:/r/user/games/bg3/lore.d"), P("D:/r/mods/bg3_mod/lore.d")}};
}
}  // namespace

TEST_CASE("lore is empty without any file") {
  FakeFileSystem fs;
  Lore lore(fs);
  lore.set_sources(sources());
  REQUIRE(lore.text().empty());
}

TEST_CASE("the profile's lore is read; the user's lore.txt replaces it") {
  FakeFileSystem fs;
  Lore lore(fs);
  lore.set_sources(sources());
  fs.seed(P("D:/r/games/bg3/lore.txt"), "\xEF\xBB\xBF  The Absolute rises.\r\n");
  REQUIRE(lore.text() == "The Absolute rises.");
  fs.seed(P("D:/r/user/games/bg3/lore.txt"), "My campaign lore.\n");
  REQUIRE(lore.text() == "My campaign lore.");
}

TEST_CASE("lore.d files of the user and the game mod are appended in file name order") {
  FakeFileSystem fs;
  Lore lore(fs);
  lore.set_sources(sources());
  fs.seed(P("D:/r/games/bg3/lore.txt"), "Base.");
  fs.seed(P("D:/r/user/games/bg3/lore.d/b.txt"), "User B.");
  fs.seed(P("D:/r/user/games/bg3/lore.d/a.txt"), "User A.");
  fs.seed(P("D:/r/user/games/bg3/lore.d/notes.md"), "ignored");
  fs.seed(P("D:/r/mods/bg3_mod/lore.d/mod.txt"), "Mod lore.");
  REQUIRE(lore.text() == "Base.\nUser A.\nUser B.\nMod lore.");
}

TEST_CASE("lore is a prompt variable of the main prompts, and the shipped default prompts use it") {
  REQUIRE(prompts::allowed_variables("main_one_on_one").allows("lore"));
  REQUIRE(prompts::allowed_variables("main_group").allows("lore"));
  for (const char* id : {"main_one_on_one", "main_group"}) {
    std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / "generic" / "prompts" / (std::string(id) + ".txt"));
    std::stringstream ss;
    ss << in.rdbuf();
    REQUIRE(ss.str().find("{lore}") != std::string::npos);
  }
}
