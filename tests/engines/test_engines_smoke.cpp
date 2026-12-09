// Smoke test: the engines library links with all its dependencies (Setup checkpoint).
#include <string>
#include <catch2/catch_test_macros.hpp>

namespace ulana::engines { const char* library_name(); }

TEST_CASE("engines library links", "[engines]") {
  REQUIRE(std::string(ulana::engines::library_name()) == "ulana_engines");
}
