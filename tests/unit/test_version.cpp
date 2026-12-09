#include <catch2/catch_test_macros.hpp>

#include "core/version.hpp"

TEST_CASE("version is set") { REQUIRE_FALSE(ulana::version().empty()); }
