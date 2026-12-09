// LanguagePlan: language codes and engine coverage.
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "core/tts/language_plan.hpp"

using namespace ulana;

namespace {
EngineAvailability all_installed(bool qwen = true) {
  EngineAvailability a;
  a.qwen3_usable = qwen;
  return a;
}
bool only_english(std::string_view folder) { return folder == "english"; }
}  // namespace

TEST_CASE("coverage table matches the data model") {
  REQUIRE(language_info("en")->pocket_folder == "english");
  REQUIRE(language_info("nl")->pocket_folder == "dutch");
  REQUIRE(language_info("nl")->qwen_id == 0);
  REQUIRE(language_info("ja")->pocket_folder.empty());
  REQUIRE(language_info("ja")->qwen_id == 2058);
  REQUIRE(language_info("it")->qwen_id == 2070);
  REQUIRE(language_info("pt")->qwen_id == 2071);
  REQUIRE(language_info("de")->kokoro_prefix.empty());  // German: English presets
  REQUIRE(language_info("fr")->kokoro_prefix == "f");
  REQUIRE(language_info("xx") == nullptr);
  int pocket = 0, qwen = 0;
  for (const auto& l : all_languages()) {
    pocket += l.pocket_folder.empty() ? 0 : 1;
    qwen += l.qwen_id ? 1 : 0;
  }
  REQUIRE(pocket == 7);
  REQUIRE(qwen == 10);
}

TEST_CASE("PocketTTS.cpp speaks its 7 languages") {
  for (const char* code : {"en", "fr", "de", "es", "it", "pt", "nl"}) {
    INFO(code);
    auto p = LanguagePlan::make(code, TtsEngineId::Pocket, all_installed());
    REQUIRE(p.engine == TtsEngineId::Pocket);
    REQUIRE(p.spoken == code);
    REQUIRE_FALSE(p.language_fallback);
    REQUIRE(p.notice.empty());
  }
}

TEST_CASE("a language PocketTTS.cpp lacks falls back to English with a notice") {
  auto p = LanguagePlan::make("ja", TtsEngineId::Pocket, all_installed());
  REQUIRE(p.spoken == "en");
  REQUIRE(p.language_fallback);
  REQUIRE(p.notice == "Japanese is not available for voices; speaking English.");
}

TEST_CASE("Qwen3-TTS speaks its 10 languages, English otherwise") {
  auto ja = LanguagePlan::make("ja", TtsEngineId::Qwen3, all_installed());
  REQUIRE(ja.engine == TtsEngineId::Qwen3);
  REQUIRE(ja.spoken == "ja");
  REQUIRE_FALSE(ja.language_fallback);
  auto nl = LanguagePlan::make("nl", TtsEngineId::Qwen3, all_installed());
  REQUIRE(nl.spoken == "en");
  REQUIRE(nl.language_fallback);
}

TEST_CASE("Qwen3-TTS not usable: PocketTTS.cpp speaks") {
  auto p = LanguagePlan::make("fr", TtsEngineId::Qwen3, all_installed(false));
  REQUIRE(p.engine == TtsEngineId::Pocket);
  REQUIRE(p.engine_fallback);
  REQUIRE(p.spoken == "fr");
}

TEST_CASE("missing PocketTTS.cpp model folder: notice names the folder") {
  EngineAvailability a;
  a.pocket_installed = only_english;
  auto fr = LanguagePlan::make("fr", TtsEngineId::Pocket, a);
  REQUIRE(fr.models_missing);
  REQUIRE(fr.notice == "Voices for French are not installed (models/pocket_tts/french).");
  auto en = LanguagePlan::make("en", TtsEngineId::Pocket, a);
  REQUIRE_FALSE(en.models_missing);
}
