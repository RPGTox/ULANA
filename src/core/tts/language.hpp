// Languages and their coverage by each engine. Pure data, OS-free.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ulana {

using LanguageCode = std::string;  // ISO 639-1, lower case ("en", "fr", ...)

struct LanguageInfo {
  std::string_view code;
  std::string_view name;           // English name, for notifications ("French")
  std::string_view pocket_folder;  // models/pocket_tts/<folder>; empty = not covered by PocketTTS.cpp
  int qwen_id = 0;                 // Qwen3-TTS codec language id; 0 = not covered
  std::string_view kokoro_prefix;  // first letter(s) of Kokoro preset ids ("a" US English, "f" French); empty = none
  std::string_view espeak_voice;   // espeak-ng voice of the Kokoro phonemizer for that language
};

// Info of a known language code, nullptr otherwise.
const LanguageInfo* language_info(std::string_view code);
// English name of a code ("French"), the code itself when unknown.
std::string language_name(std::string_view code);
// Every language ULANA knows (settings choices, tests).
const std::vector<LanguageInfo>& all_languages();

}  // namespace ulana
