// Suggestions of the participants panel.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <fstream>
#include <set>
#include <sstream>

#include "core/characters/character_list.hpp"
#include "core/manual/name_index.hpp"
#include "core/text.hpp"

using namespace ulana;
using namespace ulana::manual;

namespace {
characters::CharacterRow row(std::string name, std::string race = "", std::string id = "") {
  characters::CharacterRow r;
  r.name = std::move(name);
  r.race = std::move(race);
  r.unique_id = std::move(id);
  return r;
}
std::vector<std::string> names(const std::vector<Suggestion>& s) {
  std::vector<std::string> out;
  for (const auto& x : s) out.push_back(x.name);
  return out;
}
std::vector<characters::CharacterRow> shipped_rows(const char* game) {
  std::ifstream in(std::filesystem::path(ULANA_SOURCE_DIR) / "games" / game / "characters.csv", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return characters::rows_from_csv(ss.str());
}
}  // namespace

TEST_CASE("search_fold ignores case and accents") {
  REQUIRE(search_fold("Élodie") == "elodie");
  REQUIRE(search_fold("FARENGAR") == "farengar");
  REQUIRE(search_fold("Straße") == "strasse");
  REQUIRE(search_fold("Æsir") == "aesir");
}

TEST_CASE("ranking: name prefix, then word prefix, then anywhere; list before met; alphabetical") {
  const auto idx = NameIndex::build({row("Astarion"), row("Shadowheart"), row("Gale"), row("Wyll Ravengard"),
                                     row("Karlach"), row("Dark Urge")},
                                    {"Ashara", "shadowheart"});
  // Prefix (list, then met), then anywhere in alphabetical order.
  REQUIRE(names(idx.query("a")) == std::vector<std::string>{"Astarion", "Ashara", "Dark Urge", "Gale", "Karlach",
                                                            "Shadowheart", "Wyll Ravengard"});
  REQUIRE(names(idx.query("ra")) == std::vector<std::string>{"Wyll Ravengard", "Ashara"});  // word prefix, then anywhere
  REQUIRE(names(idx.query("SHAD")) == std::vector<std::string>{"Shadowheart"});  // met + list = one entry
  REQUIRE(idx.query("shad")[0].source == NameSource::List);
  REQUIRE(idx.query("").empty());
  REQUIRE(idx.query("zz").empty());
  REQUIRE(idx.query("a", 2).size() == 2);
  REQUIRE(names(idx.query("elo")).empty());
  const auto acc = NameIndex::build({row("Élodie")}, {});
  REQUIRE(names(acc.query("elo")) == std::vector<std::string>{"Élodie"});
}

TEST_CASE("rows with the same name are one suggestion with every row") {
  const auto idx = NameIndex::build({row("Guard", "Nord"), row("Guard", "Imperial", "g2"),
                                     row("Lydia", "Nord")},
                                    {});
  const auto s = idx.query("gua");
  REQUIRE(s.size() == 1);
  REQUIRE(s[0].rows.size() == 2);
  REQUIRE(s[0].rows[0].race == "Nord");
  REQUIRE(s[0].rows[1].race == "Imperial");
  REQUIRE(s[0].rows[1].unique_id == "g2");
  REQUIRE(idx.find("LYDIA") != nullptr);
  REQUIRE(idx.find("Nobody") == nullptr);
}

TEST_CASE("shipped lists: unique names reachable in a few letters, fast (< 2 ms per query)") {
  // The goal is 3 letters and one pick. Measured: BG3 100 %; Skyrim (2,632 unique names, many sharing
  // their first letters: "Bandit ...") 97 % with 3 letters, 99.8 % with 5, every name reachable by typing more of it.
  for (const char* game : {"bg3", "skyrim_se", "oblivion"}) {
    const auto rows = shipped_rows(game);
    REQUIRE_FALSE(rows.empty());
    const auto idx = NameIndex::build(rows, {});
    std::map<std::string, int> count;
    for (const auto& r : rows) ++count[fold_name(r.name)];
    const auto letters_needed = [&](const std::string& name) {
      const std::string f = search_fold(name);
      std::vector<std::size_t> starts{0};
      for (std::size_t i = 1; i < f.size(); ++i)
        if (f[i - 1] == ' ' && f[i] != ' ') starts.push_back(i);
      for (std::size_t k = 1; k <= f.size(); ++k)
        for (std::size_t s : starts) {
          if (s + k > f.size()) continue;
          for (const auto& sug : idx.query(f.substr(s, k)))
            if (sug.name == name) return k;
        }
      return std::size_t(999);
    };
    int unique = 0, within3 = 0, within5 = 0, reachable = 0;
    std::vector<std::string> missed;
    for (const auto& r : rows) {
      const std::string name(trim(r.name));
      if (name.empty() || count[fold_name(name)] != 1) continue;
      ++unique;
      const std::size_t k = letters_needed(name);
      if (k <= 3) ++within3;
      if (k <= 5) ++within5;
      if (k < 999) ++reachable;
      else if (missed.size() < 10) missed.push_back(name);
    }
    INFO(game << ": " << within3 << " / " << unique << " within 3 letters, " << within5 << " within 5");
    for (const auto& m : missed) UNSCOPED_INFO("never suggested: " << m);
    REQUIRE(reachable == unique);
    REQUIRE(within3 * 100 >= unique * 95);
    REQUIRE(within5 * 1000 >= unique * 995);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) (void)idx.query("ma");
    const auto per_query = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 100;
    INFO(game << ": " << per_query << " ms per query");
    REQUIRE(per_query < 2.0);
  }
}
