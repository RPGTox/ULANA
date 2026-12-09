// Raw aligner frames -> tiled timings (LipTimings.entries, LipEntry.start_ms,
// LipEntry.end_ms).
#include <catch2/catch_test_macros.hpp>

#include "core/lipsync/timings_fixup.hpp"

using namespace ulana::lipsync;

namespace {
VisemeMap visemes() {
  auto m = VisemeMap::parse("HH\tnext\nEH\tE\nL\tnn\nOW\toh\nY\tih\nS\tSS\nN\tnn\nOW\toh\nAH\taa\n");
  REQUIRE(m);
  return *m;
}
TimingsInfo info(int ms) { return {ms, "en", "arpabet"}; }
RawWord word(const char* text, int sf, int frames, std::vector<RawPhone> phones) { return {text, sf, frames, std::move(phones)}; }
}  // namespace

TEST_CASE("silences are added before, between and after words; phones tile their word", "[lipsync]") {
  RawAlignment raw;
  raw.words = {word("Hello", 10, 30, {{"HH", 10, 5}, {"EH", 15, 8}, {"L", 23, 7}, {"OW", 30, 10}}),
               word("yes", 55, 30, {{"Y", 55, 10}, {"EH", 65, 10}, {"S", 75, 10}})};
  auto t = build_timings(raw, info(1000), visemes());
  REQUIRE(t);
  const auto& e = t->entries;
  REQUIRE(e.front() == LipEntry{EntryKind::Silence, 0, 100, "", "sil"});
  REQUIRE(e[1] == LipEntry{EntryKind::Word, 100, 400, "Hello", ""});
  REQUIRE(e[2] == LipEntry{EntryKind::Phone, 100, 150, "HH", "E"});  // HH takes the next phone's class
  REQUIRE(e[5].end_ms == 400);
  REQUIRE(e[6] == LipEntry{EntryKind::Silence, 400, 550, "", "sil"});
  REQUIRE(e.back() == LipEntry{EntryKind::Silence, 850, 1000, "", "sil"});
  REQUIRE(validate(*t).empty());
}

TEST_CASE("gaps under 10 ms are closed into the earlier entry; a first word near 0 starts at 0", "[lipsync]") {
  RawAlignment raw;
  raw.words = {word("no", 0, 20, {{"N", 0, 10}, {"OW", 10, 10}}),        // 0..200
               word("no", 20, 20, {{"N", 20, 10}, {"OW", 30, 10}})};     // 200..400
  raw.words[0].start_frame = 0;
  raw.frame_rate = 100;
  // 405 ms clip: 5 ms tail -> the last word is extended.
  auto t = build_timings(raw, info(405), visemes());
  REQUIRE(t);
  REQUIRE(t->entries.back().kind == EntryKind::Phone);
  REQUIRE(t->entries.back().end_ms == 405);
  // A word starting at 5 ms starts at 0.
  raw.words = {RawWord{"no", 0, 20, {{"N", 0, 10}, {"OW", 10, 10}}}};
  raw.frame_rate = 200;  // 1 frame = 5 ms
  raw.words[0].start_frame = 1;
  auto u = build_timings(raw, info(1000), visemes());
  REQUIRE(u);
  REQUIRE(u->entries.front() == LipEntry{EntryKind::Word, 0, 105, "no", ""});
}

TEST_CASE("zero-length segments are merged; every word stays; times are clamped to the clip", "[lipsync]") {
  RawAlignment raw;
  raw.words = {word("a", 10, 0, {{"AH", 10, 0}}),                          // zero length
               word("yes", 10, 30, {{"Y", 10, 0}, {"EH", 10, 15}, {"S", 25, 15}}),
               word("no", 90, 40, {{"N", 90, 20}, {"OW", 110, 20}})};    // runs past an 1100 ms clip
  auto t = build_timings(raw, info(1100), visemes());
  REQUIRE(t);
  REQUIRE(validate(*t).empty());
  int words = 0;
  for (const auto& e : t->entries) {
    REQUIRE(e.end_ms <= 1100);
    REQUIRE(e.start_ms < e.end_ms);
    if (e.kind == EntryKind::Word) ++words;
  }
  REQUIRE(words == 3);
  REQUIRE(t->entries.back().end_ms == 1100);
}

TEST_CASE("a word without phonemes or a clip without duration is an error", "[lipsync]") {
  RawAlignment raw;
  raw.words = {word("yes", 0, 10, {})};
  REQUIRE_FALSE(build_timings(raw, info(1000), visemes()));
  raw.words = {word("yes", 0, 10, {{"Y", 0, 10}})};
  REQUIRE_FALSE(build_timings(raw, info(0), visemes()));
}

TEST_CASE("no words: one silence over the whole clip", "[lipsync]") {
  auto t = build_timings(RawAlignment{}, info(300), visemes());
  REQUIRE(t);
  REQUIRE(t->entries.size() == 1);
  REQUIRE(t->entries[0] == LipEntry{EntryKind::Silence, 0, 300, "", "sil"});
}
