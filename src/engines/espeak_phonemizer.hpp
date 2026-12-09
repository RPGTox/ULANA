// Shared espeak-ng access: espeak-ng is a process global (one voice, not thread
// safe) used by the Kokoro voice designer and by the phoneme aligner for words not in its dictionary. Every
// espeak-ng call holds espeak_mutex(); the voice is selected through espeak_select_voice() so neither user
// relies on a voice the other one changed.
#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

#include "core/lipsync/word_phonemizer.hpp"

namespace ulana::engines {

std::mutex& espeak_mutex();

// With espeak_mutex() held. Initializes espeak-ng once, its data read from <parent>/espeak-ng-data only.
bool espeak_ensure_initialized(const std::filesystem::path& parent, std::string* error);

// With espeak_mutex() held. Selects `voice` unless it is the current one; falls back to the base language
// ("fr-fr" -> "fr"). espeak crashes when phonemizing with no voice loaded: callers stop on false.
bool espeak_select_voice(const std::string& voice, std::string* error);

// IWordPhonemizer on espeak-ng: IPA of one word (numbers and abbreviations expanded by espeak-ng).
class EspeakPhonemizer final : public lipsync::IWordPhonemizer {
 public:
  explicit EspeakPhonemizer(std::filesystem::path espeak_parent) : parent_(std::move(espeak_parent)) {}
  std::string ipa(std::string_view word, std::string_view espeak_voice) override;

 private:
  std::filesystem::path parent_;
};

}  // namespace ulana::engines
