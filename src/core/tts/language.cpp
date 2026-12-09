#include "core/tts/language.hpp"

namespace ulana {

const std::vector<LanguageInfo>& all_languages() {
  // PocketTTS.cpp: the 7 pocket-tts 3 languages. Qwen3-TTS: its 10 languages (12.1, ids
  // from the qwen3-tts.cpp fork). Kokoro-82M v1.0 presets: en (a/b), fr, es, it, pt-BR, ja, zh, hi.
  static const std::vector<LanguageInfo> langs{
      {"en", "English", "english", 2050, "a", "en-us"},
      {"fr", "French", "french", 2061, "f", "fr-fr"},
      {"de", "German", "german", 2053, "", ""},
      {"es", "Spanish", "spanish", 2054, "e", "es"},
      {"it", "Italian", "italian", 2070, "i", "it"},
      {"pt", "Portuguese", "portuguese", 2071, "p", "pt-br"},
      {"nl", "Dutch", "dutch", 0, "", ""},
      {"ja", "Japanese", "", 2058, "j", "ja"},
      {"zh", "Chinese", "", 2055, "z", "cmn"},
      {"ko", "Korean", "", 2064, "", ""},
      {"ru", "Russian", "", 2069, "", ""},
  };
  return langs;
}

const LanguageInfo* language_info(std::string_view code) {
  for (const auto& l : all_languages()) {
    if (l.code == code) return &l;
  }
  return nullptr;
}

std::string language_name(std::string_view code) {
  const LanguageInfo* l = language_info(code);
  return l ? std::string(l->name) : std::string(code);
}

}  // namespace ulana
