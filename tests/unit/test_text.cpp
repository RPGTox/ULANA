// UTF-8 and path helpers.
#include <catch2/catch_test_macros.hpp>

#include "core/text.hpp"

using namespace ulana;

TEST_CASE("path <-> UTF-8 round trip keeps non-ASCII characters") {
  const std::string s = "D:/ulana-test/\xC3\x89lodie test/user";  // "Élodie test"
  const auto p = path_from_utf8(s);
  REQUIRE(to_utf8(p) == s);
  REQUIRE(to_utf8(p.filename()) == "user");
  REQUIRE(to_utf8(p.parent_path().filename()) == "\xC3\x89lodie test");
}

TEST_CASE("UTF-8 validation") {
  REQUIRE(is_valid_utf8("plain ascii"));
  REQUIRE(is_valid_utf8("\xC3\xA7\xC3\xA0 \xE2\x82\xAC \xF0\x9F\x98\x80"));
  REQUIRE_FALSE(is_valid_utf8("\xC3"));              // truncated
  REQUIRE_FALSE(is_valid_utf8("\xC0\xAF"));          // overlong
  REQUIRE_FALSE(is_valid_utf8("\xED\xA0\x80"));      // surrogate
  REQUIRE_FALSE(is_valid_utf8("\xFF"));
}

TEST_CASE("ASCII case folding leaves other bytes alone") {
  REQUIRE(ascii_lower("BG3_DX11.EXE") == "bg3_dx11.exe");
  REQUIRE(ascii_lower("\xC3\x89lodie") == "\xC3\x89lodie");
  REQUIRE(iequals_ascii("SkyrimSE.exe", "skyrimse.EXE"));
  REQUIRE_FALSE(iequals_ascii("a", "ab"));
}

TEST_CASE("relative paths are rendered with '/'") {
  const auto root = path_from_utf8("D:/root");
  REQUIRE(relative_generic(path_from_utf8("D:/root/user/games/bg3/config.ini"), root) == "user/games/bg3/config.ini");
  REQUIRE(relative_generic(root, root) == ".");
}

TEST_CASE("trim and line splitting") {
  REQUIRE(trim("  a b \t") == "a b");
  REQUIRE(trim("") == "");
  const auto lines = split_lines("a\r\nb\nc");
  REQUIRE(lines.size() == 3);
  REQUIRE(lines[0] == "a");
  REQUIRE(lines[1] == "b");
  REQUIRE(lines[2] == "c");
  REQUIRE(split_lines("a\n").size() == 1);
}
