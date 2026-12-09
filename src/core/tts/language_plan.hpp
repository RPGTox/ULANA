// LanguagePlan: which engine
// actually speaks and in which language, given the game's language, the chosen engine and what is
// installed / usable. Pure function, tested without models.
#pragma once

#include <functional>
#include <string>

#include "core/tts/language.hpp"

namespace ulana {

enum class TtsEngineId { Pocket, Qwen3 };

struct EngineAvailability {
  bool qwen3_usable = true;                         // false after a fallback (no GPU, models missing...)
  // PocketTTS.cpp model folder present for a language ("english" ... "dutch"); empty = all present.
  std::function<bool(std::string_view folder)> pocket_installed;
};

struct LanguagePlan {
  TtsEngineId engine = TtsEngineId::Pocket;
  LanguageCode spoken;             // language actually spoken
  bool language_fallback = false;  // the game's language is not available: English is spoken
  bool engine_fallback = false;    // Qwen3-TTS chosen but PocketTTS.cpp speaks
  bool models_missing = false;     // PocketTTS.cpp folder of `spoken` not installed: no voices
  std::string notice;              // text of the notification to show once, empty if none

  static LanguagePlan make(const LanguageCode& game_language, TtsEngineId chosen, const EngineAvailability& avail);
};

}  // namespace ulana
