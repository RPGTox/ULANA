// The Qwen3-TTS VoiceDesign template.
#include <catch2/catch_test_macros.hpp>

#include "core/fs/fake_filesystem.hpp"
#include "core/tts/design_template.hpp"
#include "test_support.hpp"

using namespace ulana;

TEST_CASE("voice name words") {
  REQUIRE(voice_name_words("FemaleElfHaughty") == "female elf haughty");
  REQUIRE(voice_name_words("male_orc-brute") == "male orc brute");
  REQUIRE(voice_name_words("Guard2Tired") == "guard2 tired");
  REQUIRE(voice_name_words("  Narrator ") == "narrator");
}

TEST_CASE("template lookup: user > profile > generic > built in") {
  FakeFileSystem fs;
  Root root(P("D:/r"), P("D:/r/user"));
  REQUIRE(load_design_template(fs, root, "bg3").find("{voice_name_words}") != std::string::npos);  // built in
  fs.seed(P("D:/r/games/generic/prompts/voice_design.txt"), "generic {gender}");
  REQUIRE(load_design_template(fs, root, "bg3") == "generic {gender}");
  fs.seed(P("D:/r/games/bg3/prompts/voice_design.txt"), "bg3 {gender}");
  REQUIRE(load_design_template(fs, root, "bg3") == "bg3 {gender}");
  fs.seed(P("D:/r/user/games/bg3/prompts/voice_design.txt"), "mine {gender}");
  REQUIRE(load_design_template(fs, root, "bg3") == "mine {gender}");
}

TEST_CASE("placeholders are filled; empty ones leave no stray spaces") {
  const std::string tpl = "A {gender} voice for a {race} character called \"{voice_name_words}\". {voice_hint} {age} {bio}";
  auto full = fill_design_template(tpl, "FemaleElfHaughty",
                                   {.race = "High Elf", .gender = Gender::Female, .voice_hint = "FemaleCondescending", .age = 300});
  REQUIRE(full == "A female voice for a High Elf character called \"female elf haughty\". Voice type: female condescending. About 300 years old.");
  // The hint being designed is already the voice name: not repeated.
  auto same = fill_design_template(tpl, "FemaleCondescending", {.voice_hint = "femalecondescending"});
  REQUIRE(same.find("Voice type") == std::string::npos);
  auto bare = fill_design_template(tpl, "Narrator", {});
  REQUIRE(bare.find("{") == std::string::npos);
  REQUIRE(bare.find("  ") == std::string::npos);
  REQUIRE(bare.find("narrator") != std::string::npos);
}
