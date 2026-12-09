// WritePolicy (WritePolicy.allowed_roots, WritePolicy.case_insensitive).
#include <catch2/catch_test_macros.hpp>

#include "core/fs/write_policy.hpp"
#include "core/text.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("writes inside an allowed root are allowed") {
  WritePolicy pol({P("D:/ulana"), P("D:/ulana/user")}, true);
  REQUIRE(pol.allows(P("D:/ulana/user/app.ini")));
  REQUIRE(pol.allows(P("D:/ulana/user/games/bg3/config.ini")));
  REQUIRE(pol.allows(P("D:/ulana")));
}

TEST_CASE("writes outside every root are refused") {
  WritePolicy pol({P("D:/ulana")}, true);
  REQUIRE_FALSE(pol.allows(P("C:/Users/x/AppData/Local/thing")));
  REQUIRE_FALSE(pol.allows(P("D:/other/file")));
}

TEST_CASE("'..' cannot escape a root") {
  WritePolicy pol({P("D:/ulana")}, true);
  REQUIRE_FALSE(pol.allows(P("D:/ulana/user/../../evil.txt")));
  REQUIRE(pol.allows(P("D:/ulana/user/../app.ini")));
}

TEST_CASE("prefix match is on a path component boundary") {
  WritePolicy pol({P("D:/root")}, true);
  REQUIRE_FALSE(pol.allows(P("D:/rootX/file")));
  REQUIRE(pol.allows(P("D:/root/file")));
}

TEST_CASE("case sensitivity follows the platform flag") {
  WritePolicy windows_like({P("D:/Ulana")}, true);
  REQUIRE(windows_like.allows(P("d:/ULANA/user/x")));
  WritePolicy linux_like({P("D:/home/u/Ulana")}, false);
  REQUIRE_FALSE(linux_like.allows(P("D:/home/u/ulana/user/x")));
  REQUIRE(linux_like.allows(P("D:/home/u/Ulana/user/x")));
}

TEST_CASE("relative paths are always refused (no current directory in the core)") {
  WritePolicy pol({P("D:/ulana")}, true);
  REQUIRE_FALSE(pol.allows(P("user/app.ini")));
}

TEST_CASE("transport folders can be added as roots") {
  WritePolicy pol({P("D:/ulana")}, true);
  pol.add_root(P("C:/Users/x/AppData/Local/Larian Studios/Baldur's Gate 3/Script Extender"));
  REQUIRE(pol.allows(P("C:/Users/x/AppData/Local/Larian Studios/Baldur's Gate 3/Script Extender/reply.json")));
  REQUIRE_FALSE(pol.allows(P("C:/Users/x/AppData/Local/Larian Studios/other.txt")));
}
