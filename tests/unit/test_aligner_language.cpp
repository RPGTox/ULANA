// Aligner language folders (AlignerLanguage files).
#include <catch2/catch_test_macros.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/lipsync/aligner_language.hpp"

using namespace ulana;
using namespace ulana::lipsync;

namespace {
const std::filesystem::path kRoot = "C:/ULANA/aligner";
void seed_complete(FakeFileSystem& fs, const char* json = R"({"format":1,"language":"en","phoneset":"arpabet","sample_rate":16000,"espeak_voice":"en-us"})") {
  fs.seed(kRoot / "en" / "aligner.json", json);
  fs.seed(kRoot / "en" / "acoustic" / "mdef", "x");
  fs.seed(kRoot / "en" / "acoustic" / "means", "x");
  fs.seed(kRoot / "en" / "acoustic" / "variances", "x");
  fs.seed(kRoot / "en" / "dict.dict", "yes Y EH S\n");
  fs.seed(kRoot / "en" / "visemes.tsv", "Y\tih\nEH\tE\nS\tSS\n");
  fs.seed(kRoot / "en" / "ipa_map.tsv", "j\tY\n");
}
}  // namespace

TEST_CASE("a complete folder is found", "[lipsync]") {
  FakeFileSystem fs;
  seed_complete(fs);
  auto l = load_aligner_language(fs, kRoot, "en");
  REQUIRE(l);
  REQUIRE(l->phoneset == "arpabet");
  REQUIRE(l->espeak_voice == "en-us");
  REQUIRE(l->sample_rate == 16000);
  REQUIRE(l->acoustic == kRoot / "en" / "acoustic");
  REQUIRE(l->visemes.classify("S") == "SS");
}

TEST_CASE("an incomplete or unsupported folder is not found, with the reason", "[lipsync]") {
  {
    FakeFileSystem fs;
    auto r = load_aligner_language(fs, kRoot, "fr");
    REQUIRE_FALSE(r);
    REQUIRE(r.error().find("aligner.json") != std::string::npos);
  }
  {
    FakeFileSystem fs;
    seed_complete(fs, R"({"format":2,"phoneset":"arpabet"})");
    REQUIRE_FALSE(load_aligner_language(fs, kRoot, "en"));
  }
  {
    FakeFileSystem fs;
    seed_complete(fs, R"({"format":1})");
    REQUIRE_FALSE(load_aligner_language(fs, kRoot, "en"));
  }
  for (const char* missing : {"acoustic/mdef", "dict.dict", "visemes.tsv", "ipa_map.tsv"}) {
    FakeFileSystem fs;
    seed_complete(fs);
    // Re-seeding is not removal: build a fresh one without that file.
    FakeFileSystem partial;
    for (const char* f : {"aligner.json", "acoustic/mdef", "acoustic/means", "acoustic/variances", "dict.dict", "visemes.tsv",
                          "ipa_map.tsv"}) {
      if (std::string(f) == missing) continue;
      partial.seed(kRoot / "en" / f, *fs.read_text(kRoot / "en" / f));
    }
    INFO(missing);
    REQUIRE_FALSE(load_aligner_language(partial, kRoot, "en"));
  }
  FakeFileSystem fs;
  REQUIRE_FALSE(load_aligner_language(fs, kRoot, "../en"));
}
