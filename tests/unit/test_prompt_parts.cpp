// Prompt parts.
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>

#include "core/fs/fake_filesystem.hpp"
#include "core/prompts/prompt_parts.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;
using namespace ulana::prompts;

namespace {
struct Rig {
  FakeFileSystem fs;
  std::vector<std::string> notices;
  PromptParts parts{fs,
                    {P("D:/r/games/generic/prompts"), P("D:/r/games/bg3/prompts"), P("D:/r/user/games/bg3/prompts")},
                    [this](const std::string& n) { notices.push_back(n); }};
  Rig() { fs.set_write_policy(WritePolicy({P("D:/r/user")}, true)); }
};
}  // namespace

TEST_CASE("lookup order: user override, then the game profile, then the generic profile") {
  Rig r;
  r.fs.seed(P("D:/r/games/generic/prompts/greeting.txt"), "Hello {name}.\n");
  REQUIRE(r.parts.text("greeting") == "Hello {name}.");
  REQUIRE(r.parts.source("greeting") == PartSource::Generic);
  r.fs.seed(P("D:/r/games/bg3/prompts/greeting.txt"), "Greetings, {name}.\n");
  REQUIRE(r.parts.text("greeting") == "Greetings, {name}.");
  REQUIRE(r.parts.source("greeting") == PartSource::Profile);
  REQUIRE(r.parts.write_user("greeting", "Hail, {name}!"));
  REQUIRE(r.parts.text("greeting") == "Hail, {name}!");
  REQUIRE(r.parts.source("greeting") == PartSource::User);
  REQUIRE(r.parts.default_text("greeting") == "Greetings, {name}.");
  REQUIRE(r.parts.reset_to_default("greeting"));
  REQUIRE(r.parts.text("greeting") == "Greetings, {name}.");
}

TEST_CASE("an edited file is read again at the next use (no restart)") {
  Rig r;
  r.fs.seed(P("D:/r/games/generic/prompts/nudge.txt"), "First.\n");
  REQUIRE(r.parts.text("nudge") == "First.");
  r.fs.seed(P("D:/r/games/generic/prompts/nudge.txt"), "Second.\n");  // seed moves the file time on
  REQUIRE(r.parts.text("nudge") == "Second.");
}

TEST_CASE("a missing part reads as empty text and is reported once, never a built-in string") {
  Rig r;
  REQUIRE(r.parts.text("switch_steps_in").empty());
  REQUIRE(r.parts.text("switch_steps_in").empty());
  REQUIRE(r.parts.source("switch_steps_in") == PartSource::Missing);
  REQUIRE(r.notices.size() == 1);
  REQUIRE(r.notices[0].find("switch_steps_in") != std::string::npos);
}

TEST_CASE("BOM and CRLF from an editor are removed; inner line breaks and spaces are kept") {
  Rig r;
  r.fs.seed(P("D:/r/games/generic/prompts/list_join.txt"), "\xEF\xBB\xBF, \r\n and \r\n");
  REQUIRE(r.parts.text("list_join") == ", \n and ");
}

TEST_CASE("allowed variables: the part's own + the common ones; actions allow key, name, player_name") {
  REQUIRE(allowed_variables("greeting").allows("name"));
  REQUIRE(allowed_variables("greeting").allows("game_name"));
  REQUIRE_FALSE(allowed_variables("greeting").allows("bios"));
  REQUIRE(allowed_variables("main_group").allows("csv_faction"));
  REQUIRE(allowed_variables("action_follow").allows("key"));
}

TEST_CASE("the shipped generic profile has every part, using only allowed variables") {
  const auto dir = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / "generic" / "prompts";
  for (const auto& def : part_catalog()) {
    INFO(def.id);
    std::ifstream in(dir / (def.id + ".txt"), std::ios::binary);
    REQUIRE(in.good());
    std::stringstream ss;
    ss << in.rdbuf();
    const auto allowed = allowed_variables(def.id);
    for (const auto& v : variables_in(ss.str())) {
      INFO(v);
      REQUIRE(allowed.allows(v));
    }
  }
}
