// ULANA INI codec.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/config/ini_codec.hpp"

using namespace ulana;

TEST_CASE("basic document: sections, keys, comments, spaces trimmed") {
  auto doc = parse_ini("; header\n\n[Overlay]\n# comment\noverlay_scale = 1.5\n  font_size=18  \n[Client]\nlog_level = info\n");
  REQUIRE(doc);
  REQUIRE(doc->sections.size() == 2);
  REQUIRE(doc->get("Overlay", "overlay_scale").value() == "1.5");
  REQUIRE(doc->get("Overlay", "font_size").value() == "18");
  REQUIRE(doc->get("Client", "log_level").value() == "info");
  REQUIRE_FALSE(doc->get("Client", "nope"));
  REQUIRE_FALSE(doc->get("Nope", "x"));
}

TEST_CASE("unquoted value keeps inner ';' and '#' and quotes") {
  auto doc = parse_ini("[A]\nk = a ; b # c \"d\"\n");
  REQUIRE(doc);
  REQUIRE(doc->get("A", "k").value() == "a ; b # c \"d\"");
}

TEST_CASE("quoted values and escapes") {
  auto doc = parse_ini("[A]\nk1 = \"  padded  \"\nk2 = \"line1\\nline2\\ttab \\\"q\\\" \\\\\"\nk3 = \";starts\"\nk4 =\n");
  REQUIRE(doc);
  REQUIRE(doc->get("A", "k1").value() == "  padded  ");
  REQUIRE(doc->get("A", "k2").value() == "line1\nline2\ttab \"q\" \\");
  REQUIRE(doc->get("A", "k3").value() == ";starts");
  REQUIRE(doc->get("A", "k4").value() == "");
}

TEST_CASE("format_value quotes only when needed and round-trips") {
  for (std::string v : {std::string("plain"), std::string(""), std::string("  lead"), std::string("trail "),
                        std::string("multi\nline"), std::string(";semi"), std::string("#hash"),
                        std::string("\"quoted"), std::string("tab\there"), std::string("back\\slash"),
                        std::string("\xC3\x89lodie")}) {
    const std::string text = "[S]\nk = " + format_ini_value(v) + "\n";
    auto doc = parse_ini(text);
    REQUIRE(doc);
    REQUIRE(doc->get("S", "k").value() == v);
  }
  REQUIRE(format_ini_value("plain") == "plain");
  REQUIRE(format_ini_value("back\\slash") == "back\\slash");
  REQUIRE(format_ini_value(" x") == "\" x\"");
}

TEST_CASE("CRLF input reads like LF, BOM ignored") {
  auto a = parse_ini("[A]\r\nk = v\r\n");
  auto b = parse_ini("\xEF\xBB\xBF[A]\nk = v\n");
  REQUIRE(a);
  REQUIRE(b);
  REQUIRE(a->get("A", "k").value() == "v");
  REQUIRE(b->get("A", "k").value() == "v");
}

TEST_CASE("raw value text is kept for unknown keys") {
  auto doc = parse_ini("[A]\nk = \"x\\ty\"\n");
  REQUIRE(doc);
  REQUIRE(doc->sections[0].entries[0].raw == "\"x\\ty\"");
  REQUIRE(doc->sections[0].entries[0].value == "x\ty");
}

TEST_CASE("corrupt files are detected") {
  auto bad = [](std::string_view text) { return !parse_ini(text).has_value(); };
  REQUIRE(bad(std::string("[A]\nk = a\0b\n", 12)));            // NUL
  REQUIRE(bad("[A]\nk = \xC3\n"));                               // invalid UTF-8
  REQUIRE(bad("[A]\nk = 1\n[A]\nj = 2\n"));                      // duplicate section
  REQUIRE(bad("[A]\nk = 1\nk = 2\n"));                           // duplicate key
  REQUIRE(bad("[A]\nk = \"unterminated\n"));                     // unterminated quote
  REQUIRE(bad("[A]\nk = \"x\" trailing\n"));                     // text after closing quote
  REQUIRE(bad("[A]\nk = \"bad \\q escape\"\n"));                 // unknown escape
  REQUIRE(bad("[A]\njust some text\n"));                         // neither header nor key
  REQUIRE(bad("k = 1\n[A]\n"));                                  // key outside a section
  REQUIRE(bad("[A b]\n"));                                       // bad section name
  REQUIRE(bad("[A]\nBadKey = 1\n"));                             // key must be [a-z0-9_]+
  REQUIRE(bad("[A\nk = 1\n"));                                   // unterminated header
}

TEST_CASE("corrupt reason names the line") {
  auto r = parse_ini("[A]\nk = 1\n\nnot a key\n");
  REQUIRE_FALSE(r);
  REQUIRE(r.error().line == 4);
  REQUIRE_FALSE(r.error().reason.empty());
}

TEST_CASE("valid samples are not corrupt") {
  REQUIRE(parse_ini(""));
  REQUIRE(parse_ini("; only a comment\n"));
  REQUIRE(parse_ini("[A]\n"));
  REQUIRE(parse_ini("[A_1]\nk_2 = 3\n"));
}

TEST_CASE("the game mod's settings (mod.<id> in [GameMod]) load back; malformed dotted keys are refused") {
  auto doc = parse_ini("[GameMod]\nmod.lipgen_folder = D:/Tools/LipGenerator\nmod.add_key = KeyG\n");
  REQUIRE(doc);
  REQUIRE(doc->get("GameMod", "mod.lipgen_folder").value() == "D:/Tools/LipGenerator");
  REQUIRE(doc->get("GameMod", "mod.add_key").value() == "KeyG");
  for (const char* bad : {"[A]\n.k = 1\n", "[A]\nk. = 1\n", "[A]\nmod..k = 1\n", "[A]\nMod.k = 1\n"}) {
    INFO(bad);
    REQUIRE_FALSE(parse_ini(bad));
  }
  REQUIRE_FALSE(is_ini_key("mod.add_key"));  // setting ids stay plain
}
