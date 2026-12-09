// Golden prompts. The expected messages of fixed scenarios (tests/data/golden_prompts/*.json) are rebuilt
// with ULANA's builder, the game profile's parts and the scenario's main prompt text. Leading whitespace of
// each line is ignored.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

#include "core/prompts/prompt_builder.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace ulana::prompts;
using nlohmann::json;

namespace {
std::string without_indent(const std::string& s) {
  std::string out;
  std::size_t start = 0;
  for (;;) {
    const std::size_t nl = s.find('\n', start);
    std::string_view line = std::string_view(s).substr(start, nl == std::string::npos ? std::string::npos : nl - start);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    out += line;
    if (nl == std::string::npos) break;
    out += '\n';
    start = nl + 1;
  }
  return out;
}

PromptInput input_from(const json& c) {
  PromptInput in;
  in.group = c["group"];
  for (const auto& p : c["participants"]) {
    PromptCharacter pc;
    auto& ch = pc.character;
    ch.name = p["name"];
    ch.base_name = ch.name;
    ch.key = "name:" + fold_name(ch.name);
    ch.race = p["race"];
    ch.gender = p["gender"];
    ch.bio = p["bio"];
    ch.generic_bio = false;  // the scenarios give every bio in full
    pc.is_player = p.value("is_player", false);
    if (p.contains("armour")) pc.armour = p["armour"].get<std::vector<std::string>>();
    if (p.contains("weapons")) pc.weapons = p["weapons"].get<std::vector<std::string>>();
    in.participants.push_back(std::move(pc));
  }
  for (const auto& t : c["history"]) {
    HistoryTurn turn;
    if (t.contains("events")) turn.events = t["events"].get<std::vector<std::string>>();
    if (t.contains("lines"))
      for (const auto& l : t["lines"]) {
        const std::string sp = l["speaker"];
        turn.lines.push_back({"name:" + fold_name(sp), sp, l["text"], l.value("narration", false), false});
      }
    in.history.push_back(std::move(turn));
  }
  in.memory_variants = c["memory_variants"].get<std::vector<std::string>>();
  in.lore = c.value("lore", "");
  in.common = {{"game", c["game"].get<std::string>()}, {"language", "English"}};
  in.context_size = 1'000'000;
  return in;
}
}  // namespace

TEST_CASE("golden prompts: ULANA builds the expected messages") {
  const auto dir = std::filesystem::path(ULANA_SOURCE_DIR) / "tests" / "data" / "golden_prompts";
  int cases = 0;
  for (const auto& e : std::filesystem::directory_iterator(dir)) {
    if (e.path().extension() != ".json") continue;
    std::ifstream in(e.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const json c = json::parse(ss.str());
    DYNAMIC_SECTION(c["case"].get<std::string>()) {
      test::ShippedParts sp(c["game"].get<std::string>().c_str());
      sp.set(c["group"] ? "main_group" : "main_one_on_one", c["main_text"].get<std::string>());
      const auto built = build_prompt(input_from(c), *sp.parts, TokenCounter());
      const auto& expected = c["expected"];
      REQUIRE(built.warnings.empty());
      REQUIRE(built.messages.size() == expected.size());
      for (std::size_t i = 0; i < expected.size(); ++i) {
        INFO("message " << i);
        REQUIRE(built.messages[i].role == expected[i]["role"].get<std::string>());
        REQUIRE(without_indent(built.messages[i].content) == without_indent(expected[i]["content"].get<std::string>()));
      }
    }
    ++cases;
  }
  REQUIRE(cases >= 4);
}
