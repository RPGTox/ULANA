// Token estimate.
#include <catch2/catch_test_macros.hpp>

#include "core/prompts/token_estimate.hpp"

using namespace ulana::prompts;

TEST_CASE("estimate = Unicode characters / ratio, rounded up") {
  TokenCounter t(3.5);
  REQUIRE(t.estimate("") == 0);
  REQUIRE(t.estimate("abcdefg") == 2);              // 7 / 3.5
  REQUIRE(t.estimate("abcdefgh") == 3);             // 8 / 3.5 -> 2.29 -> 3
  REQUIRE(utf8_length("Faerûn") == 6);              // û is two bytes, one character
  REQUIRE(t.estimate("\xE4\xBD\xA0\xE5\xA5\xBD") == 1);  // two CJK characters
}

TEST_CASE("the server's exact count is used when it answers, else the estimate") {
  TokenCounter exact(3.5, [](const std::string& s) -> std::optional<int> {
    if (s == "unknown") return std::nullopt;
    return 42;
  });
  REQUIRE(exact.count("anything") == 42);
  REQUIRE(exact.count("unknown") == 2);
  REQUIRE(TokenCounter(0.0).ratio() == 3.5);  // an invalid ratio falls back to the default
}
