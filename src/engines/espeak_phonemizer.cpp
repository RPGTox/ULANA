#include "engines/espeak_phonemizer.hpp"

#include <espeak-ng/speak_lib.h>

#include "core/log/log.hpp"
#include "core/text.hpp"

namespace ulana::engines {

namespace {
bool g_initialized = false;
std::string g_voice;  // current espeak-ng voice; empty = none
}  // namespace

std::mutex& espeak_mutex() {
  static std::mutex m;
  return m;
}

bool espeak_ensure_initialized(const std::filesystem::path& parent, std::string* error) {
  if (g_initialized) return true;
  const std::string p = ulana::to_utf8(parent);
  if (espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 0, p.c_str(), espeakINITIALIZE_DONT_EXIT) < 0) {
    if (error) *error = "espeak-ng initialization failed (data in " + p + "/espeak-ng-data?)";
    return false;
  }
  g_initialized = true;
  g_voice.clear();
  return true;
}

bool espeak_select_voice(const std::string& voice, std::string* error) {
  if (!g_initialized) {
    if (error) *error = "espeak-ng is not initialized";
    return false;
  }
  if (voice == g_voice) return true;
  g_voice.clear();
  std::string name = voice;
  if (espeak_SetVoiceByName(name.c_str()) != EE_OK) {
    name = voice.substr(0, voice.find('-'));
    if (name == voice || espeak_SetVoiceByName(name.c_str()) != EE_OK) {
      if (error) *error = "espeak-ng has no voice for language '" + voice + "'";
      return false;
    }
  }
  g_voice = voice;
  return true;
}

std::string EspeakPhonemizer::ipa(std::string_view word, std::string_view espeak_voice) {
  std::lock_guard lock(espeak_mutex());
  std::string error;
  if (!espeak_ensure_initialized(parent_, &error) || !espeak_select_voice(std::string(espeak_voice), &error)) {
    log::warn("lipsync", "{}", error);
    return {};
  }
  const std::string text(word);
  const void* p = text.c_str();
  std::string out;
  const int mode = 0x02;  // IPA, no tie, no separator: ipa_map strips the marks
  while (p) {
    const char* r = espeak_TextToPhonemes(&p, espeakCHARS_UTF8, mode);
    if (!r) break;
    if (!out.empty() && *r) out += ' ';
    out += r;
  }
  return out;
}

}  // namespace ulana::engines
