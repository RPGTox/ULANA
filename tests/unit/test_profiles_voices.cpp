// game.json voice and language fields: language, voices.defaults,
// voices.fallbacks, voices.kokoro_presets, hotkeys.talk; name folding.
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <filesystem>
#include <string>

#include "core/config/catalog.hpp"
#include "core/games/profile_registry.hpp"
#include "core/text.hpp"

using namespace ulana;

namespace {
std::optional<GameProfile> parse(const std::string& extra, std::string* problem = nullptr) {
  const std::string text = R"({"format": 1, "id": "sk", "display_name": "Skyrim")" + extra + "}";
  return parse_game_profile(text, "sk", "windows", ulana_catalog(), {}, nullptr, problem);
}
}  // namespace

TEST_CASE("voice and language profile fields are parsed") {
  auto p = parse(R"(,
    "language": "FR",
    "hotkeys": { "speak": "KeyV", "talk": "KeyG" },
    "voices": {
      "defaults": { "male": "MaleNord", "female": "FemaleNord", "narrator": "Narrator" },
      "fallbacks": [
        { "race": "Nord", "gender": "male", "voice": "MaleNord" },
        { "race": "High Elf", "voice": "ElfAny" },
        { "gender": "female", "voice": "FemaleDefault" }
      ],
      "kokoro_presets": {
        "by_race": { "Orc": ["am_onyx", "am_fenrir"] },
        "by_voice_hint": { "MaleOldGrumpy": ["bm_george"] }
      }
    })");
  REQUIRE(p);
  REQUIRE(p->language == "fr");
  REQUIRE(p->hotkeys.at("talk") == "KeyG");
  REQUIRE(p->voices.default_male == "MaleNord");
  REQUIRE(p->voices.narrator == "Narrator");
  REQUIRE(p->voices.fallbacks.size() == 3);
  REQUIRE(p->voices.fallbacks[0].race == "nord");  // folded
  REQUIRE(p->voices.fallbacks[0].gender == "male");
  REQUIRE(p->voices.fallbacks[1].race == "high elf");
  REQUIRE(p->voices.fallbacks[1].gender.empty());
  REQUIRE(p->voices.fallbacks[2].race.empty());
  REQUIRE(p->voices.kokoro_by_race.at("orc") == std::vector<std::string>{"am_onyx", "am_fenrir"});
  REQUIRE(p->voices.kokoro_by_voice_hint.at("maleoldgrumpy") == std::vector<std::string>{"bm_george"});
}

TEST_CASE("bad voice and language profile fields are refused with a reason") {
  std::string why;
  REQUIRE_FALSE(parse(R"(, "language": "xx")", &why));
  REQUIRE(why.find("language") != std::string::npos);
  REQUIRE_FALSE(parse(R"(, "voices": { "fallbacks": [ { "race": "Nord" } ] })", &why));
  REQUIRE_FALSE(parse(R"(, "voices": { "fallbacks": [ { "gender": "other", "voice": "x" } ] })", &why));
  REQUIRE_FALSE(parse(R"(, "voices": { "kokoro_presets": { "by_race": { "Orc": "am_onyx" } } })", &why));
  REQUIRE_FALSE(parse(R"(, "hotkeys": { "shout": "KeyX" })", &why));
}

TEST_CASE("a profile without voice and language fields still loads") {
  auto p = parse("");
  REQUIRE(p);
  REQUIRE(p->language.empty());
  REQUIRE(p->voices.fallbacks.empty());
}

TEST_CASE("fold_name lowers ASCII and accented capitals and trims") {
  REQUIRE(fold_name("  FemaleElfHaughty ") == "femaleelfhaughty");
  REQUIRE(fold_name("\xC3\x89lodie") == fold_name("\xC3\xA9LODIE"));                 // Élodie / éLODIE
  REQUIRE(fold_name("\xC5\x81UKASZ") == "\xC5\x82ukasz");                            // Ł -> ł
  REQUIRE(fold_name("\xD0\x91\xD0\xBE\xD1\x80\xD0\xB8\xD1\x81") == "\xD0\xB1\xD0\xBE\xD1\x80\xD0\xB8\xD1\x81");  // Борис
  REQUIRE(fold_name("\xC5\xB8") == "\xC3\xBF");                                       // Ÿ -> ÿ
}

TEST_CASE("the shipped profiles parse with their voice and language fields") {
  // The real games/ folder (checked in the repo): profiles must stay valid as voice data is added.
  for (const char* id : {"generic", "bg3", "skyrim_se"}) {
    INFO(id);
    const auto path = std::filesystem::path(ULANA_SOURCE_DIR) / "games" / id / "game.json";
    std::string text;
    {
      FILE* f = std::fopen(path.string().c_str(), "rb");
      REQUIRE(f != nullptr);
      char buf[4096];
      size_t n;
      while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
      std::fclose(f);
    }
    std::string problem;
    auto p = parse_game_profile(text, id, "windows", ulana_catalog(), [](std::string_view) { return std::string("X"); },
                                nullptr, &problem);
    INFO(problem);
    REQUIRE(p);
    REQUIRE_FALSE(p->language.empty());
    REQUIRE(p->hotkeys.contains("talk"));
  }
}
