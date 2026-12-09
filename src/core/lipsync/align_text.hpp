// The words of a line for forced alignment: split on spaces and punctuation,
// apostrophes inside a word kept ("don't"), tokens without a letter or digit skipped.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ulana::lipsync {

struct AlignWord {
  std::string text;    // as written in the line (curly apostrophe made straight)
  std::string lookup;  // dictionary form: ASCII lower case
};

std::vector<AlignWord> tokenize_for_alignment(std::string_view line);

}  // namespace ulana::lipsync
