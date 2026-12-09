// IWordPhonemizer: IPA of a word that is not in the aligner's dictionary (game
// names, numbers, abbreviations). Real: engines/espeak_phonemizer (espeak-ng, shared with Kokoro).
#pragma once

#include <string>
#include <string_view>

namespace ulana::lipsync {

class IWordPhonemizer {
 public:
  virtual ~IWordPhonemizer() = default;
  // IPA of one word in the espeak-ng voice; empty when impossible. Thread-safe.
  virtual std::string ipa(std::string_view word, std::string_view espeak_voice) = 0;
};

}  // namespace ulana::lipsync
