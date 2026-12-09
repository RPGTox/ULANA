// The .ulana.ls writer / reader (protocol/lipsync/ulana-ls.md; LipTimings, LipEntry, LsHeader).
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/lipsync/ls_format.hpp"

using namespace ulana::lipsync;

namespace {
// An example file.
const char* kExample =
    "ulana-ls\t1\n"
    "duration_ms\t1240\n"
    "language\ten\n"
    "phoneset\tarpabet\n"
    "visemes\tulana15\n"
    "audio\tline_12.wav\n"
    "line_id\t12\n"
    "text\tHello, Astarion.\n"
    "\n"
    "s\t0\t90\t\tsil\n"
    "w\t90\t420\tHello\t\n"
    "p\t90\t150\tHH\tE\n"
    "p\t150\t230\tEH\tE\n"
    "p\t230\t300\tL\tnn\n"
    "p\t300\t420\tOW\toh\n"
    "s\t420\t510\t\tsil\n"
    "w\t510\t1160\tAstarion\t\n"
    "p\t510\t580\tAE\taa\n"
    "p\t580\t660\tS\tSS\n"
    "p\t660\t720\tT\tDD\n"
    "p\t720\t800\tAE\taa\n"
    "p\t800\t870\tR\tRR\n"
    "p\t870\t940\tIY\tih\n"
    "p\t940\t1010\tAH\taa\n"
    "p\t1010\t1160\tN\tnn\n"
    "s\t1160\t1240\t\tsil\n";

LipTimings small() {
  LipTimings t;
  t.duration_ms = 500;
  t.language = "en";
  t.phoneset = "arpabet";
  t.entries = {{EntryKind::Silence, 0, 100, "", "sil"},
               {EntryKind::Word, 100, 400, "Yes", ""},
               {EntryKind::Phone, 100, 200, "Y", "ih"},
               {EntryKind::Phone, 200, 300, "EH", "E"},
               {EntryKind::Phone, 300, 400, "S", "SS"},
               {EntryKind::Silence, 400, 500, "", "sil"}};
  return t;
}

std::string replace(std::string s, const std::string& from, const std::string& to) {
  const auto p = s.find(from);
  REQUIRE(p != std::string::npos);
  return s.replace(p, from.size(), to);
}
}  // namespace

TEST_CASE("the contract example parses, and writing it back gives the same text", "[lipsync]") {
  auto f = parse_ls(kExample);
  REQUIRE(f);
  REQUIRE(f->timings.duration_ms == 1240);
  REQUIRE(f->timings.language == "en");
  REQUIRE(f->header.audio == "line_12.wav");
  REQUIRE(f->header.line_id == 12u);
  REQUIRE(f->header.text == "Hello, Astarion.");
  REQUIRE(f->timings.entries.size() == 17);
  REQUIRE(f->timings.entries[1] == LipEntry{EntryKind::Word, 90, 420, "Hello", ""});
  REQUIRE(write_ls(f->timings, f->header) == kExample);
}

TEST_CASE("round trip of a written file; tabs and newlines in the text become spaces", "[lipsync]") {
  LsHeader h;
  h.text = "Yes.\tReally\nyes";
  const auto text = write_ls(small(), h);
  REQUIRE(text.find("text\tYes. Really yes\n") != std::string::npos);
  REQUIRE(text.find('\r') == std::string::npos);
  auto f = parse_ls(text);
  REQUIRE(f);
  REQUIRE(f->timings == small());
  REQUIRE_FALSE(f->header.line_id);
  REQUIRE(f->header.audio.empty());
}

TEST_CASE("CRLF and a BOM are accepted", "[lipsync]") {
  std::string crlf;
  for (char c : std::string(kExample)) {
    if (c == '\n') crlf += '\r';
    crlf += c;
  }
  REQUIRE(parse_ls("\xEF\xBB\xBF" + crlf));
}

TEST_CASE("unknown header keys and unknown entry kinds are skipped", "[lipsync]") {
  auto s = replace(kExample, "visemes\tulana15\n", "visemes\tulana15\nfuture_key\twhatever\n");
  s += "x\t0\t1240\tsomething\tnew\n";
  auto f = parse_ls(s);
  REQUIRE(f);
  REQUIRE(f->timings.entries.size() == 17);
}

TEST_CASE("broken files are refused with the reason", "[lipsync]") {
  REQUIRE_FALSE(parse_ls(""));
  REQUIRE_FALSE(parse_ls("hello\n"));
  REQUIRE_FALSE(parse_ls(replace(kExample, "ulana-ls\t1", "ulana-ls\t2")));
  REQUIRE_FALSE(parse_ls(replace(kExample, "phoneset\tarpabet\n", "")));      // required key missing
  REQUIRE_FALSE(parse_ls(replace(kExample, "duration_ms\t1240", "duration_ms\t0")));
  REQUIRE_FALSE(parse_ls(replace(kExample, "s\t420\t510", "s\t400\t510")));    // overlap
  REQUIRE_FALSE(parse_ls(replace(kExample, "s\t1160\t1240", "s\t1160\t1300"))); // past the clip
  REQUIRE_FALSE(parse_ls(replace(kExample, "s\t1160\t1240", "s\t1160\t1200"))); // does not reach the end
  REQUIRE_FALSE(parse_ls(replace(kExample, "p\t300\t420\tOW", "p\t300\t400\tOW")));  // phones do not cover the word
  REQUIRE_FALSE(parse_ls(replace(kExample, "p\t230\t300\tL\tnn", "p\t230\t300\tL\tzz")));  // unknown viseme
  REQUIRE_FALSE(parse_ls(replace(kExample, "s\t0\t90", "s\t90\t90")));        // start >= end
  auto bad = parse_ls(replace(kExample, "w\t90\t420\tHello", "w\t95\t420\tHello"));
  REQUIRE_FALSE(bad);
  REQUIRE(bad.error().find("entry 2") != std::string::npos);
}

TEST_CASE("validate() refuses phonemes outside a word and empty timings", "[lipsync]") {
  auto t = small();
  t.entries.insert(t.entries.begin() + 1, LipEntry{EntryKind::Phone, 100, 100, "Y", "ih"});
  REQUIRE_FALSE(validate(t).empty());
  LipTimings empty;
  empty.duration_ms = 10;
  empty.language = "en";
  empty.phoneset = "arpabet";
  REQUIRE_FALSE(validate(empty).empty());
  REQUIRE(validate(small()).empty());
}
