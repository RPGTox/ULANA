// Phone -> ulana15 mouth shape class: a language folder's visemes.tsv.
#pragma once

#include <map>
#include <string>
#include <string_view>

#include "core/expected.hpp"

namespace ulana::lipsync {

class VisemeMap {
 public:
  // "phone<TAB>class" lines; '#' comments and blank lines ignored; class "next" = the next phone's class.
  static Expected<VisemeMap, std::string> parse(std::string_view tsv);

  // Class of `phone` (stress digits removed, case-insensitive); `next` is the following phone of the same
  // word, empty when last. An unknown phone gives "sil".
  std::string classify(std::string_view phone, std::string_view next = {}) const;
  bool knows(std::string_view phone) const;

 private:
  std::map<std::string, std::string, std::less<>> map_;
};

// "AH0" -> "AH": the dictionary phone without its stress digits, upper case.
std::string normalize_phone(std::string_view phone);

}  // namespace ulana::lipsync
