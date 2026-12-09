// Condensing at the memory limit.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/memory/condenser.hpp"
#include "core/memory/summarizer.hpp"
#include "core/llm/fake_llm.hpp"
#include "prompt_test_support.hpp"

using namespace ulana;
using namespace ulana::memory;

namespace {
// 1 token per character: easy limits.
const prompts::TokenCounter kTokens{1.0};
std::vector<std::string> entries(int n, std::size_t size = 20) {
  std::vector<std::string> v;
  for (int i = 0; i < n; ++i) v.push_back("Entry " + std::to_string(i) + " " + std::string(size, 'x'));
  return v;
}
}  // namespace

TEST_CASE("under the limit: nothing is asked, nothing changes") {
  int asked = 0;
  const auto e = entries(5);
  auto r = condense(e, 10000, kTokens, [&](const std::string&) { ++asked; return std::string("no"); });
  REQUIRE(asked == 0);
  REQUIRE(r.entries == e);
  REQUIRE_FALSE(r.condensed);
}

TEST_CASE("over the limit: the older entries become one, the last three stay word for word") {
  const auto e = entries(6);
  std::string seen;
  auto r = condense(e, 120, kTokens, [&](const std::string& text) {
    seen = text;
    return std::string("They met several times.");
  });
  REQUIRE(seen == e[0] + "\n" + e[1] + "\n" + e[2]);
  REQUIRE(r.condensed);
  REQUIRE(r.entries == std::vector<std::string>{"They met several times.", e[3], e[4], e[5]});
}

TEST_CASE("fewer than two older entries: everything is condensed") {
  const auto e = entries(4, 60);
  std::string seen;
  auto r = condense(e, 100, kTokens, [&](const std::string& text) {
    seen = text;
    return std::string("All of it.");
  });
  REQUIRE(seen == e[0] + "\n" + e[1] + "\n" + e[2] + "\n" + e[3]);
  REQUIRE(r.entries == std::vector<std::string>{"All of it."});
}

TEST_CASE("condensing fails: the entries stay, then the oldest are forgotten until it fits") {
  const auto e = entries(6);  // 28 characters each
  auto r = condense(e, 100, kTokens, [](const std::string&) { return std::string(); });
  REQUIRE_FALSE(r.condensed);
  REQUIRE(r.forgotten == 3);
  REQUIRE(r.entries == std::vector<std::string>{e[3], e[4], e[5]});
}

TEST_CASE("still too long after condensing: the oldest entries are forgotten, never the last one") {
  const auto e = entries(5, 200);
  auto r = condense(e, 50, kTokens, [](const std::string&) { return std::string("Short."); });
  REQUIRE(r.entries.size() == 1);
  REQUIRE(r.entries[0] == e[4]);
}

TEST_CASE("the limit is min(max_memory_tokens, 30 % of the context)") {
  test::ShippedParts sp("generic");
  llm::FakeLlm llm;
  prompts::TokenCounter tokens{1.0};
  Summarizer s{llm, *sp.parts, tokens};
  SummarySettings st;
  st.max_memory_tokens = 700;
  st.context_size = 8192;
  s.set_context({}, {}, st);
  REQUIRE(s.memory_limit() == 700);
  st.context_size = 1000;
  s.set_context({}, {}, st);
  REQUIRE(s.memory_limit() == 300);
}

TEST_CASE("the shipped condensing part asks for capitals word for word") {
  test::ShippedParts sp("generic");
  REQUIRE(sp.parts->text("condense").find("CAPITAL LETTERS word for word") != std::string::npos);
}
