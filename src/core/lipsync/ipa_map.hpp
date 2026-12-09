// espeak-ng IPA -> the aligner model's phones: a language folder's ipa_map.tsv.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/expected.hpp"

namespace ulana::lipsync {

class IpaMap {
 public:
  // "ipa<TAB>phone phone ..." lines; '#' comments and blank lines ignored.
  static Expected<IpaMap, std::string> parse(std::string_view tsv);

  // Model phones of an IPA string, longest match first. Stress / length marks, combining diacritics,
  // spaces, '_' and '-' are ignored. Empty when a symbol has no mapping.
  std::vector<std::string> to_model_phones(std::string_view ipa) const;

 private:
  std::vector<std::pair<std::string, std::vector<std::string>>> entries_;  // longest IPA key first
};

}  // namespace ulana::lipsync
