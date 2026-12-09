// Languages offered in the settings: the speaking, recognition and design language of a game.
// Coverage per engine lives in core/tts/language.hpp.
#pragma once

#include <string>
#include <vector>

namespace ulana {

inline const std::vector<std::string>& language_codes() {
  static const std::vector<std::string> codes{"en", "fr", "de", "es", "it", "pt", "nl", "ja", "zh", "ko", "ru"};
  return codes;
}

}  // namespace ulana
